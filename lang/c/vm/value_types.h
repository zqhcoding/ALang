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

#ifndef __VM_VALUE_TYPES_H__
#define __VM_VALUE_TYPES_H__

// Heap value payloads extracted from vm.h: List/Dict/Set, the
// channel/waitGroup/mutex/atomic/coScope sync payloads, the Object
// instance and the lazy Iterator. All are GC-managed containers
// reachable from Slot values.

#include "vm/gc_weak.h"
#include "vm/slot.h"
#include "vm/gc.h"
#include "vm/flat_hash_map.h"
#include "vm/ordered_hash_map.h"
#include "api/lang_module.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct HeapFrame;

namespace lang {
namespace vm {

// Mutex: non-reentrant, FIFO waiter queue. The data is a raw
// C-heap allocation owned by the channel-style object (leaked at exit like
// WaitGroupData/ChannelData).
struct MutexWaiter {
  HeapFrame *hf;
  bool acquired;
};
struct MutexData {
  mutable std::mutex mu;  // guards locked/owner/waiters (parallel workers)
  bool locked{false};
  HeapFrame *owner{nullptr};
  std::deque<MutexWaiter> waiters;
  // Intrusive node for the OWNING frame's held-mutex list: the dead-owner
  // release at cancel/DONE bookkeeping walks the dying frame's list to
  // transfer or free every lock it still held. Mutated under mu by the
  // frame acquiring/releasing; read at frame death (the dying frame is
  // quiescent, and every traversal re-checks owner == hf before acting).
  MutexData *nextOwned{nullptr};
  // Executor frame depth of the owning frame at acquisition (E().frameDepth_
  // when OwnedList::Push ran). PopFrame releases entries whose acquisition
  // frame has been popped: a lock taken inside a frame that returns without
  // unlock - or unwinds past the critical section into a catch that keeps
  // the coroutine alive - must not stay owned forever (the lazy dead-owner
  // reclaim only fires for DONE owners, so a live owner wedges the lock).
  size_t ownedFrameDepth{0};
};

// Atomic int cell: single-word RMW primitives; the M:N
// migration maps these onto std::atomic<int64_t> acquire/release.
struct AtomicData {
  std::atomic<int64_t> value{0};
};

// coScope: structured-concurrency scope. Children are
// registered at run(); wait() joins all and applies fail-fast.
struct ScopeData {
  mutable std::mutex mu;  // guards children registration (parallel workers)
  std::vector<HeapFrame *> children;
};

// Per-container observer callbacks (trackable containers): both slots are
// traced/unrefed/cleared wherever the container's elements are (the three
// GC surfaces). Write observer receives [container, op, key, newValue,
// oldValue]; a dict write names the op "add" when the key is new and "set"
// when it replaces an entry, and oldValue is the replaced value (void when
// the write inserted or the operation has no single previous element). Read
// observer receives [container, key]. Void slot = no observer.
struct ContainerObservers {
  Slot writeFn;
  Slot readFn;
  bool HasAny() const { return writeFn.Type() != SlotInvalid || readFn.Type() != SlotInvalid; }
};

struct List {
  GcHeader header;  // GC header (MUST be first field)
  std::vector<Slot, SlabAlloc<Slot>> elements;
  std::vector<int64_t, SlabAlloc<int64_t>> intElements;
  bool intMode{true};
  // Lazily allocated observer set (nullptr = untracked: zero-cost fast path).
  ContainerObservers *observers{nullptr};

  void FlushIntElements() {
    if (!intMode) {
      return;
    }
    elements.reserve(intElements.size());
    for (int64_t v : intElements) {
      elements.emplace_back(Slot::Int(v));
    }
    intElements.clear();
    intElements.shrink_to_fit();
    intMode = false;
  }

  size_t Len() const { return intMode ? intElements.size() : elements.size(); }

  // The observer payload is a plain new/delete allocation: every free path
  // (rc zero, sweep) runs this destructor, so the callbacks' slots release
  // exactly once with the container.
  ~List() {
    delete observers;
    observers = nullptr;
  }
};

// Dict: insertion-ordered hash map with heterogeneous Slot keys (preserves type).
// CPython compact-dict layout: a dense entries vector (key/value pairs in
// first-insertion order) plus a sparse int32 probe index. Iteration
// (ForEach/begin()/keys()) yields entries in first-insertion order; overwriting
// an existing key keeps its original position. GC passes must visit entries
// only via entries.ForEach() -- dead (erased) entries hold no slot references.
struct Dict {
  GcHeader header;  // GC header (MUST be first field)
  OrderedHashMap<Slot, Slot, SlotHash, SlotEqual, SlabAlloc> entries;
  ContainerObservers *observers{nullptr};

  ~Dict() {
    delete observers;
    observers = nullptr;
  }
};

// Set: hash set with heterogeneous Slot members (preserves type)
struct Set {
  GcHeader header;  // GC header (MUST be first field)
  FlatHashSet<Slot, SlotHash, SlotEqual, SlabAlloc> members;
  ContainerObservers *observers{nullptr};

  ~Set() {
    delete observers;
    observers = nullptr;
  }
};

// Channel waiters: parked coroutines (senders carry their pinned value).
// All Slots stored here are pinned with GcRef and unpinned on removal, so
// the GC never sees an unpinned buffered value.
struct ChannelSendWaiter {
  HeapFrame *hf;
  Slot value;
  bool consumed;
  // Set by close() (not by a receiver's handoff): the parked send wakes to
  // throw ChannelClosedError - its value was dropped, not delivered.
  bool closedWake{false};
};
struct ChannelRecvWaiter {
  HeapFrame *hf;
  bool hasValue;
  Slot value;
  bool consumed;
  // Delivery order of a landed handoff (ChannelData::deliverSeq). Kept so a
  // teardown can re-queue an unconsumed delivered value in FIFO position
  // relative to other re-queued values and later buffered ones.
  uint64_t deliverSeq{0};
};
struct ChannelData {
  size_t cap;
  bool closed{false};
  // Guards buffer/waiters/closed: channel ops may run on parallel worker
  // threads. Held across waiter registration but NOT across parks (a parked
  // op returns to the scheduler, releasing the lock; resume re-enters).
  mutable std::mutex mu;
  std::deque<Slot> buffer;
  // Values a landed handoff left behind when the receiving select was torn
  // down (cancelled/committed elsewhere) before its coroutine resumed. Each
  // entry keeps the delivery sequence it was handed out with; recv drains
  // this queue BEFORE the buffer - a re-queued value is older than every
  // buffered value (receivers park only on an empty buffer) and older than
  // every parked sender. Not bounded by cap: the value already passed the
  // capacity check when it was originally delivered.
  std::deque<std::pair<uint64_t, Slot>> orphanQueue;
  // Monotonic delivery counter under mu; stamped on every direct handoff.
  uint64_t deliverSeq{0};
  std::deque<ChannelSendWaiter> sendWaiters;
  std::deque<ChannelRecvWaiter> recvWaiters;
};

struct WaitGroupData {
  int counter{0};
  mutable std::mutex mu;  // guards counter/waiters (parallel workers)
  std::vector<HeapFrame *> waiters;
};

// Weak-reference payload (WeakRef() objects): holds the referent WITHOUT a
// refcount unit. The weak registry (gc.h WeakRegistry) owns the clearing
// protocol - when the referent dies, every registered node pointing at it
// is nulled under the target's shard lock, so a get() after death yields
// void. The prev/next links thread all nodes of one target into the
// registry's list and are only touched under that target's shard lock; the
// referent is atomic because get() samples it before taking the lock (the
// fast dead-check). The payload is raw C-heap like the other sync payloads;
// it must NEVER be root-traced (the referent must be allowed to die) and
// never released as a child slot (no unit is held).
struct WeakRefData {
  std::atomic<GcHeader *> referent{nullptr};
  WeakRefData *prev{nullptr};
  WeakRefData *next{nullptr};
  // The registry serves two target kinds: GcHeader-managed heap values and
  // CallableExt (function/graph/class values, manual refcounting). The
  // referent stays a raw pointer either way; these fields route the
  // registry operations and reconstruct the callable slot form on upgrade.
  bool callableTarget{false};
  uint8_t callableSlotKind{0};
};

// Weak-container modes (WeakKeyDict/WeakValueDict/WeakDict/WeakSet).
enum WeakContainerMode {
  WeakContainer_WeakKey = 0,    // keys weak (identity), values strong
  WeakContainer_WeakValue = 1,  // keys strong (dict key rules), values weak
  WeakContainer_WeakBoth = 2,   // both sides weak; either death prunes
  WeakContainer_WeakSet = 3,    // elements weak (identity)
};

// Weak-container payload: the container delegates its storage to an inner
// plain dict/set held in the container object's own attrs (the fully traced
// and released storage path), whose weak sides are WeakRef wrapper objects -
// the wrapper holds the referent without a unit, so the inner container's
// strong edges stop at the wrappers and a dead referent never pins anything.
// The registry clears a wrapper's referent when its target dies; the
// container prunes wrapper-keyed or wrapper-valued entries lazily on access,
// so an entry vanishes at the next observation after its weak side dies.
// The wrapperFor map reuses one wrapper per live weak-side object (identity
// lookup by raw pointer) and holds raw borrows only - the inner container
// owns every wrapper, so each pointer is valid exactly while its entry
// lives, and the map entry is erased at prune time before the wrapper can
// be freed. No GC pointers live in this payload.
struct WeakContainerData {
  WeakContainerMode mode{WeakContainer_WeakKey};
  uint32_t innerAttrId{0};  // interned name id of the attrs slot holding the inner dict/set
  // Identity-reuse map for key-side WeakRef wrappers. The map OWNS one
  // refcount unit per stored wrapper: the prune releases inner-container
  // entries while the map's borrows are still in place, so a wrapper can be
  // freed (and slab-poisoned) before the map's own cleanup runs - the raw
  // borrow would make the stale-entry dead-check dereference freed memory.
  // The owned unit keeps every wrapper alive until the map erases it (or
  // the container dies, which releases the whole map below). The key is the
  // target's raw address, covering header-managed and callable targets.
  std::unordered_map<void *, Object *> wrapperFor;

  ~WeakContainerData() {
    for (auto &kv : wrapperFor) {
      if (kv.second != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(kv.second));
      }
    }
  }
};

// Object instance: stores attributes and reference to class definition
struct Object {
  GcHeader header;        // GC header (MUST be first field)
  std::string className;  // Class name
  FlatHashMap<uint32_t, Slot, Uint32Hash, Uint32Equal, SlabAlloc>
    attrs;                // Object attributes (interned name IDs, fast flat hash map)
  size_t classCodeIndex;  // Index to class definition in codes_
  // Dense GC class-counter id (see GcCollector::RegisterClassCounterId);
  // 0 = unclassified (native/module-namespace/adapter objects). Stamped at
  // the same sites that set className / classCodeIndex.
  uint32_t classCounterId{0};
  List *listData{nullptr};                        // Optional list data for list objects
  Dict *dictData{nullptr};                        // Optional dict data for dict objects
  Set *setData{nullptr};                          // Optional set data for set objects
  WaitGroupData *waitData{nullptr};               // Optional waitGroup data
  MutexData *mutexData{nullptr};                  // mutex() payload
  AtomicData *atomicData{nullptr};                // atomic() payload
  ScopeData *scopeData{nullptr};                  // coScope() payload
  ChannelData *chanData{nullptr};                 // Optional channel data (channel objects)
  WeakRefData *weakData{nullptr};                 // WeakRef() payload (no refcount on referent)
  WeakContainerData *weakContainerData{nullptr};  // WeakKeyDict/WeakValueDict/WeakDict/WeakSet payload
  // Generator object payload: the suspended HeapFrame of a generator function
  // call. GC-managed - pinned (GcRef) while referenced here, released when the
  // object dies (destructor + the gc.cc child-clearing paths).
  HeapFrame *generatorHf{nullptr};
  std::vector<Slot, SlabAlloc<Slot>> flatAttrs;
  // Monotonic candidacy hint (see CanBeCycleMember in gc.cc): set when any
  // attr or flatAttr value EVER holds a back-edge-capable GC pointer (any
  // GcPtr that is not a String/Bytes leaf). Never cleared - a removal can
  // only narrow the real graph, and a stale-set bit costs one candidacy at
  // worst. Int/float/bool/string/bytes attribute values leave the bit clear,
  // which is what makes instance churn (Node.val = i, Point.Init(i, i+1))
  // provably cycle-free and skippable by the cycle collector.
  bool attrsEverHeldGc{false};

  // Every attrs/flatAttrs write site must route its value through this
  // (call sites grep-able as NoteAttrValue). One predictable branch on the
  // hot path; concurrent writes on the same object are user-ordered per
  // Same tracking as the attrs themselves.
  void NoteAttrValue(const Slot &v) {
    if (!attrsEverHeldGc) {
      const void *p = v.GcPtr();
      if (p != nullptr && v.Type() != SlotString && v.Type() != SlotBytes) {
        attrsEverHeldGc = true;
      }
    }
  }

  // Data-struct attach with a REAL reference (RC-primary discipline): the
  // owning Object pins its list/dict/set data for as long as the field is
  // set and releases the pin on overwrite and on death (~Object plus the
  // shared UnrefChildSlots release, which routes through these setters).
  // The pin makes parent->data an ordinary refcounted edge, which is what
  // the cycle collector's edge/ref correspondence requires (and what lets a
  // data struct outlive a dying parent when an iterator still pins it).
  void SetListData(List *l) { SetDataChild(reinterpret_cast<GcHeader **>(&listData), reinterpret_cast<GcHeader *>(l)); }
  void SetDictData(Dict *d) { SetDataChild(reinterpret_cast<GcHeader **>(&dictData), reinterpret_cast<GcHeader *>(d)); }
  void SetSetData(Set *s) { SetDataChild(reinterpret_cast<GcHeader **>(&setData), reinterpret_cast<GcHeader *>(s)); }

  // The sync payloads (waitGroup/mutex/atomic/channel/scope) are raw C-heap
  // allocations (unlike listData/dictData/setData, which are GC-managed), so
  // they must be deleted here. UnrefChildSlots and ClearChildSlots delete
  // them BEFORE calling this destructor and null the pointers; this
  // destructor is the safety net for objects freed outside those paths
  // (native payloads tied to the object lifetime). The data-struct
  // pins are released here for the same reason - the shared release paths
  // null the fields first, so this only fires for a free that bypassed them.
  ~Object() {
    if (generatorHf != nullptr) {
      GcUnref(reinterpret_cast<GcHeader *>(generatorHf));
      generatorHf = nullptr;
    }
    // Data-struct pins are NOT released here: SetDataChild defers every
    // detach release to the collector (DeferDataChildRelease), so the fields
    // are null on every sanctioned free path and the pending list owns the
    // pins. The generator pin keeps its safety-net release (raw C++ owner).
    delete waitData;
    waitData = nullptr;
    delete mutexData;
    mutexData = nullptr;
    delete atomicData;
    atomicData = nullptr;
    delete chanData;
    chanData = nullptr;
    delete scopeData;
    scopeData = nullptr;
    // The weak payload unlinks itself from the registry before the delete:
    // a freed node left in a target's list would hand the next clear a
    // dangling pointer (the clear writes through the node's atomic).
    if (weakData != nullptr) {
      WeakRegistry::Detach(weakData);
      weakData = nullptr;
    }
    delete weakContainerData;
    weakContainerData = nullptr;
  }

 private:
  // One data-child attach: pin the incoming child, swap the field, drop the
  // outgoing child's pin. A same-child re-attach keeps its existing pin.
  static void SetDataChild(GcHeader **field, GcHeader *next) {
    GcHeader *prev = *field;
    if (prev == next) {
      return;
    }
    if (next != nullptr) {
      GcRef(next);
    }
    *field = next;
    if (prev != nullptr) {
      // Detach: the pin release is DEFERRED to the next safepoint round
      // (GcCollector::DrainPendingDataReleases, barrier-quiesced). An inline
      // GcUnref here would destroy the child - cascading into its entries
      // buffers - while borrow windows over those buffers (eval-stack
      // materializations, module-API handouts) may still be open; the
      // deferred release restores the orphan-sweep lifetime model (the
      // memory stays pinned until a round) while keeping the refcount
      // accounting real for the cycle collector. The collector's own round
      // drains run GcUnrefNoCandidate: the release is bookkeeping, not a
      // mutator decrement.
      GcCollector::instance().DeferDataChildRelease(prev);
    }
  }
};

// Lazy iterator kinds. Each maps to how `next()` advances the iterator.
enum IteratorKind {
  IteratorInvalid = 0,
  IteratorList,       // forward over a List (index-based)
  IteratorDict,       // forward over a Dict's keys (insertion-ordered)
  IteratorSet,        // forward over a Set's members
  IteratorStr,        // forward over a GcString (codepoint-based)
  IteratorBytes,      // forward over a GcBytes (byte-based)
  IteratorReversed,   // backward over a List
  IteratorEnumerate,  // wraps a source iterator, yields (index, value) pairs
  IteratorZip,        // wraps N source iterators, yields lists of values
  IteratorMap,        // wraps a function + N source iterators
  IteratorFilter,     // wraps a predicate function + source iterator
  IteratorGenerator,  // wraps a generator function's HeapFrame (iter(gen))
  IteratorNative,     // callback-driven generator created via module_api
};

// Iterator object: GC-managed lazy iterator backing the iter()/next() protocol.
// `container` holds the underlying GC object (List/Dict/Set/GcString/GcBytes
// or a source Iterator for Enumerate/Zip/Map/Filter). `slots` holds extra
// GC slots (e.g. map/filter callables, zip sources) that must be traced.

// Releases the handout pins a LangSlot carries: staged string buffers and
// object handout pins. Defined in module_api.cc; shared by the Iterator
// destructor and the module-api Next entry.
void ReleaseLangSlotHandout(const LangSlot &s);

struct Iterator {
  GcHeader header;  // GC header (MUST be first field)
  IteratorKind kind{IteratorInvalid};
  GcHeader *container{nullptr};  // GC object being iterated (GcRef'd)
  // The container OBJECT backing a container-backed iterator (its header is
  // GcRef'd alongside `container`). Read-observer notifications need the
  // object layer: the tracked flag and the observers payload live there, and
  // the callback receives the container object as its first argument.
  // Null for non-container kinds and for containers without an object
  // wrapper (weak-container snapshots).
  Object *ownerObj{nullptr};
  int64_t index{0};  // current position
  // Yield cap captured at creation: the live entry count the source held
  // when the iterator was made. Container-backed advances stop once the
  // consumed ordinal reaches it, so loop-body mutations (append / put) that
  // grow the source cannot extend the loop into an unbounded walk; removals
  // end the loop early through the live-length checks. Set by CreateIterator
  // for the list/dict/set kinds only.
  int64_t bound{INT64_MAX};
  // Native-protocol read mode captured by the module-api Iter entry:
  // false (default) fires element-read events and propagates observers at
  // each advance, true fires the plain read event only.
  bool consumeReads{false};
  // Extra slots referenced by the iterator (callables for map/filter, source
  // iterators for enumerate/zip). GcRef'd/GcUnref'd manually.
  std::vector<Slot, SlabAlloc<Slot>> slots;
  // Native generator source (IteratorNative only), created via the module_api
  // NewIterator entry. The module owns nativeCtx; the VM invokes next
  // on each advance and destroy exactly once when the iterator is collected.
  // Contract: slots produced by next must be freshly created GC objects or
  // value slots - the nativeCtx must NOT hold GC references (the VM does not
  // trace through it).
  void *nativeCtx{nullptr};
  bool (*nativeNext)(void *nativeCtx, LangSlot *out){nullptr};
  void (*nativeDestroy)(void *nativeCtx){nullptr};

  // Last key/value pair handed out through the module-api Next entry, kept
  // so the handout pins stay valid until the next Next call, the call-end
  // sweep, or iterator destruction - the same callback-scope discipline the
  // per-kind module-api iteration entries used before the container
  // protocol. A module that keeps a value longer must copy it or RetainObject
  // it. Zeroed by the call-end sweep, so the destructor only ever sees pins
  // from the scope that still owns them.
  LangSlot pendingKey{};
  LangSlot pendingVal{};

  ~Iterator() {
    ReleaseLangSlotHandout(pendingKey);
    ReleaseLangSlotHandout(pendingVal);
    if (kind == IteratorNative && nativeDestroy != nullptr) {
      void *ctx = nativeCtx;
      nativeCtx = nullptr;
      nativeDestroy(ctx);
    }
  }

  void Reset() {
    index = 0;
    slots.clear();
    if (container != nullptr && !IsInterned(container)) {
      // The iterator owns its container for every kind (CreateIterator pins
      // it); releasing the iterator's state must drop that hold.
      GcUnref(container);
    }
    if (ownerObj != nullptr) {
      // Same ownership contract for the object-level hold (read-observer
      // notifications keep the observers payload reachable through it).
      GcUnref(reinterpret_cast<GcHeader *>(ownerObj));
    }
    container = nullptr;
    ownerObj = nullptr;
    kind = IteratorInvalid;
  }
};

template <>
struct GcTypeFor<lang::vm::Iterator> {
  static constexpr GcType value = GcType_Iterator;
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_VALUE_TYPES_H__
