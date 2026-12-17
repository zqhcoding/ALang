/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Weak-reference registry implementation. See gc_weak.h for the protocol
// contract; the ordering invariants live in the GcUnrefImpl destroy hooks
// (gc.h) and the FreeObject choke point (gc.cc).

#include "vm/gc_weak.h"

#include <mutex>
#include <unordered_map>

#include "vm/gc.h"
#include "vm/slot.h"
#include "vm/value_types.h"

namespace lang {
namespace vm {

namespace {

constexpr size_t kWeakShards = 64;

struct WeakShard {
  std::mutex mu;
  // target raw address -> head of the intrusive WeakRefData list. The key
  // covers both target kinds (GcHeader-managed heap values and CallableExt):
  // entries exist only while at least one node is attached and detach/clear
  // erase empty entries, so a freed header's address can never collide with
  // a live callable's entry.
  std::unordered_map<void *, WeakRefData *> map;
};

WeakShard &ShardOf(void *target) {
  static WeakShard shards[kWeakShards];
  const uintptr_t addr = reinterpret_cast<uintptr_t>(target);
  return shards[(addr >> 6) % kWeakShards];
}

// The link/unlink/clear bodies are shared by the header and callable entry
// points; the callers hold the target's shard lock.
void AttachUnderLock(WeakShard &shard, void *target, WeakRefData *wr) {
  auto it = shard.map.find(target);
  if (it == shard.map.end()) {
    shard.map.emplace(target, wr);
    wr->prev = nullptr;
    wr->next = nullptr;
  } else {
    WeakRefData *head = it->second;
    wr->prev = nullptr;
    wr->next = head;
    head->prev = wr;
    it->second = wr;
  }
}

void UnlinkUnderLock(WeakShard &shard, void *target, WeakRefData *wr) {
  if (wr->prev != nullptr) {
    wr->prev->next = wr->next;
  } else {
    auto it = shard.map.find(target);
    if (it != shard.map.end()) {
      if (wr->next != nullptr) {
        it->second = wr->next;
      } else {
        shard.map.erase(it);
      }
    }
  }
  if (wr->next != nullptr) {
    wr->next->prev = wr->prev;
  }
  wr->prev = nullptr;
  wr->next = nullptr;
  wr->referent.store(nullptr, std::memory_order_release);
}

void ClearUnderLock(WeakShard &shard, void *target) {
  auto it = shard.map.find(target);
  if (it == shard.map.end()) {
    return;
  }
  WeakRefData *node = it->second;
  while (node != nullptr) {
    WeakRefData *next = node->next;
    node->referent.store(nullptr, std::memory_order_release);
    node->prev = nullptr;
    node->next = nullptr;
    node = next;
  }
  shard.map.erase(it);
}

}  // namespace

void WeakRegistry::Attach(GcHeader *target, WeakRefData *wr) {
  if (target == nullptr || wr == nullptr || IsInterned(target)) {
    return;
  }
  wr->callableTarget = false;
  wr->callableSlotKind = 0;
  WeakShard &shard = ShardOf((void *)target);
  std::lock_guard<std::mutex> lock(shard.mu);
  AttachUnderLock(shard, (void *)target, wr);
  // The refered bit lets FreeObject skip the shard lock for objects nobody
  // ever weak-referenced; it is never cleared while the object lives (a
  // stale bit costs one empty lookup on the death path), and FreeObject
  // clears it together with the dying bit before the slot is recycled.
  target->sweepGrace.fetch_or(kWeakReferedBit, std::memory_order_acq_rel);
}

void WeakRegistry::AttachCallable(CallableExt *target, WeakRefData *wr, uint8_t slotKind) {
  if (target == nullptr || wr == nullptr) {
    return;
  }
  wr->callableTarget = true;
  wr->callableSlotKind = slotKind;
  WeakShard &shard = ShardOf((void *)target);
  std::lock_guard<std::mutex> lock(shard.mu);
  AttachUnderLock(shard, (void *)target, wr);
  target->weakFlags.fetch_or(kWeakReferedBit, std::memory_order_acq_rel);
}

void WeakRegistry::Detach(WeakRefData *wr) {
  if (wr == nullptr) {
    return;
  }
  void *target = (void *)wr->referent.load(std::memory_order_relaxed);
  if (target == nullptr) {
    return;  // already cleared by the target's death (or never attached)
  }
  WeakShard &shard = ShardOf(target);
  std::lock_guard<std::mutex> lock(shard.mu);
  if ((void *)wr->referent.load(std::memory_order_relaxed) != target) {
    return;  // cleared between the load and the lock - nothing to unlink
  }
  UnlinkUnderLock(shard, target, wr);
}

void WeakRegistry::ClearTarget(GcHeader *target) {
  if (target == nullptr) {
    return;
  }
  WeakShard &shard = ShardOf((void *)target);
  std::lock_guard<std::mutex> lock(shard.mu);
  ClearUnderLock(shard, (void *)target);
}

void WeakRegistry::ClearCallable(CallableExt *target) {
  if (target == nullptr) {
    return;
  }
  WeakShard &shard = ShardOf((void *)target);
  std::lock_guard<std::mutex> lock(shard.mu);
  // The dying flag goes up before any node is nulled, so an upgrade that
  // acquires the lock after this point declines even if it saw the
  // referent before the clear.
  target->weakFlags.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
  ClearUnderLock(shard, (void *)target);
}

GcHeader *WeakRegistry::Upgrade(WeakRefData *wr) {
  if (wr == nullptr || wr->callableTarget) {
    return nullptr;
  }
  GcHeader *t = wr->referent.load(std::memory_order_relaxed);
  if (t == nullptr) {
    return nullptr;
  }
  if (IsInterned(t)) {
    // Interned referents are immortal: no unit needs to change hands (the
    // intern table outlives every observer), and no registry node exists.
    return t;
  }
  WeakShard &shard = ShardOf((void *)t);
  std::lock_guard<std::mutex> lock(shard.mu);
  // Re-read under the lock: the clear may have run between the first load
  // and the lock acquisition.
  t = wr->referent.load(std::memory_order_relaxed);
  if (t == nullptr) {
    return nullptr;
  }
  if ((t->sweepGrace.load(std::memory_order_relaxed) & kWeakDyingFlag) != 0) {
    return nullptr;
  }
  const uint64_t rc = t->refcount.load(std::memory_order_relaxed) & ~kInternedFlag;
  if (rc == 0) {
    // The destroying thread's decrement already landed but the dying flag
    // and the clear have not - declining here is the lynchpin that keeps
    // the upgrade from resurrecting a condemned object.
    return nullptr;
  }
  t->refcount.fetch_add(1, std::memory_order_acq_rel);
  return t;
}

CallableExt *WeakRegistry::UpgradeCallable(WeakRefData *wr) {
  if (wr == nullptr || !wr->callableTarget) {
    return nullptr;
  }
  auto *t = reinterpret_cast<CallableExt *>((void *)wr->referent.load(std::memory_order_relaxed));
  if (t == nullptr) {
    return nullptr;
  }
  WeakShard &shard = ShardOf((void *)t);
  std::lock_guard<std::mutex> lock(shard.mu);
  // Re-read under the lock: the clear may have run between the first load
  // and the lock acquisition.
  t = reinterpret_cast<CallableExt *>((void *)wr->referent.load(std::memory_order_relaxed));
  if (t == nullptr) {
    return nullptr;
  }
  if ((t->weakFlags.load(std::memory_order_relaxed) & kWeakDyingFlag) != 0) {
    return nullptr;
  }
  // fetch_add's previous value closes the decrement/add window by
  // construction: a previous value of zero (or below, should the deleting
  // thread already have passed the dying check on another path) means the
  // destroying thread's last decrement landed, so the unit goes back and
  // the upgrade declines; a previous value of one or more means the pending
  // decrement reads our unit as a surviving one.
  const int prev = t->refcount.fetch_add(1, std::memory_order_acq_rel);
  if (prev <= 0) {
    t->refcount.fetch_sub(1, std::memory_order_acq_rel);
    return nullptr;
  }
  return t;
}

}  // namespace vm
}  // namespace lang
