/**
 * Copyright 2025 Zhang Qinghua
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
#include "vm/value_types.h"

namespace lang {
namespace vm {

namespace {

constexpr size_t kWeakShards = 64;

struct WeakShard {
  std::mutex mu;
  // target header -> head of the intrusive WeakRefData list. An entry
  // exists only while at least one node is attached; detach/clear erase
  // empty entries so the map does not grow with dead targets.
  std::unordered_map<GcHeader *, WeakRefData *> map;
};

WeakShard &ShardOf(GcHeader *target) {
  static WeakShard shards[kWeakShards];
  const uintptr_t addr = reinterpret_cast<uintptr_t>(target);
  return shards[(addr >> 6) % kWeakShards];
}

}  // namespace

void WeakRegistry::Attach(GcHeader *target, WeakRefData *wr) {
  if (target == nullptr || wr == nullptr || IsInterned(target)) {
    return;
  }
  WeakShard &shard = ShardOf(target);
  std::lock_guard<std::mutex> lock(shard.mu);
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
  // The refered bit lets FreeObject skip the shard lock for objects nobody
  // ever weak-referenced; it is never cleared while the object lives (a
  // stale bit costs one empty lookup on the death path), and FreeObject
  // clears it together with the dying bit before the slot is recycled.
  target->sweepGrace.fetch_or(kWeakReferedBit, std::memory_order_acq_rel);
}

void WeakRegistry::Detach(WeakRefData *wr) {
  if (wr == nullptr) {
    return;
  }
  GcHeader *target = wr->referent.load(std::memory_order_relaxed);
  if (target == nullptr) {
    return;  // already cleared by the target's death (or never attached)
  }
  WeakShard &shard = ShardOf(target);
  std::lock_guard<std::mutex> lock(shard.mu);
  if (wr->referent.load(std::memory_order_relaxed) != target) {
    return;  // cleared between the load and the lock - nothing to unlink
  }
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

void WeakRegistry::ClearTarget(GcHeader *target) {
  if (target == nullptr) {
    return;
  }
  WeakShard &shard = ShardOf(target);
  std::lock_guard<std::mutex> lock(shard.mu);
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

GcHeader *WeakRegistry::Upgrade(WeakRefData *wr) {
  if (wr == nullptr) {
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
  WeakShard &shard = ShardOf(t);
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

}  // namespace vm
}  // namespace lang
