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

#include "vm/vm.h"
#include "vm/gc.h"
#include "vm/crash_dump.h"
#include "common/logger.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

// ========== Crash forensics shared state (gc round ring + slab bust ring) ==========
//
// Written by Collect / the integrity guards, read by the crash dump emitters
// (lang::vm::EmitGcRoundCrashTrace below). Fixed rings, no allocation, plain
// reads tolerated in signal context on the faulting thread.
namespace {
struct GcRoundRec {
  uint64_t seq{0};
  int64_t steadyMs{0};
  uint64_t freed{0};
  uint64_t sharedNodes{0};
  uint64_t pages{0};
};
GcRoundRec gGcRounds[32];
std::atomic<uint64_t> gGcRoundIdx{0};

struct SlabBustRec {
  uint64_t kind{0};  // 1=canary 2=chain 3=cache 4=foreign-free
  uint64_t bucket{0};
  uint64_t node{0};
  int64_t steadyMs{0};
};
SlabBustRec gSlabBusts[8];
std::atomic<uint64_t> gSlabBustIdx{0};

const char *SlabOpName(uint64_t op) {
  static const char *kNames[] = {"none",      "cache-pop",      "refill-shared", "refill-carve",
                                 "free-push", "surplus-return", "malloc"};
  return op < sizeof(kNames) / sizeof(kNames[0]) ? kNames[op] : "?";
}

const char *SlabBustName(uint64_t kind) {
  static const char *kNames[] = {"?",           "canary",      "chain",       "cache",    "foreign-free",
                                 "pop-linkage", "double-free", "stale-write", "wild-free"};
  return kind < sizeof(kNames) / sizeof(kNames[0]) ? kNames[kind] : "?";
}
}  // namespace

// ========== GC heap live-bytes trace (mem_suite ASan verification) ==========
//
// RSS is not a leak signal under ASan: the allocator quarantines freed chunks
// and adds redzones, so RSS climbs even when every allocation is released.
// This env-gated trace exposes the signal that actually matters - the GC
// heap's byte footprint (reserved slab pages + live malloc-fallback buffers,
// SlabAllocator::ReservedBytes) - as periodic "ALLOC_TRACE <ms> <bytes>" lines
// on stderr. mem_monitor.al parses them and verifies the slope.
// __sanitizer_get_current_allocated_bytes is deliberately NOT used: the MSVC
// ASan runtime's counter collapses toward 0 after any large (secondary
// allocator) free, and Linux mmap'd slab pages are invisible to it anyway.
// Enabled only when built with ASan and AL_GC_ALLOC_TRACE_MS is set to a
// millisecond interval.

#if defined(__SANITIZE_ADDRESS__)
#define LANG_ASAN_ACTIVE 1
#elif defined(__clang__) && defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LANG_ASAN_ACTIVE 1
#endif
#endif

#if defined(LANG_ASAN_ACTIVE)
#include <sanitizer/asan_interface.h>
#endif

namespace {

long long SteadyNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

struct AllocTrace {
  bool on = false;
  long long intervalMs = 0;
  long long lastMs = 0;
  uint64_t stride = 0;

  AllocTrace() {
    const char *env = std::getenv("AL_GC_ALLOC_TRACE_MS");
    if (env == nullptr) {
      return;
    }
#ifdef LANG_ASAN_ACTIVE
    long long ms = std::atoll(env);
    if (ms > 0) {
      intervalMs = ms;
      on = true;
      lastMs = SteadyNowMs();
    }
#endif
  }

  void MaybeEmit() {
    // Throttle the clock query: check time only every 1024 allocations.
    if ((++stride & 0x3FF) != 0) {
      return;
    }
    long long now = SteadyNowMs();
    if (now - lastMs < intervalMs) {
      return;
    }
    lastMs = now;
#ifdef LANG_ASAN_ACTIVE
    // The third field is the live GC object count (all-objects list walk).
    // ReservedBytes is a ratchet for churn workloads (pages never return to
    // the OS and the carve plateau tracks the transient per-round demand),
    // so the leak verdict must key on live growth, not reserved growth.
    std::fprintf(stderr, "ALLOC_TRACE %lld %zu %zu\n", now, lang::vm::GcCollector::instance().slab().ReservedBytes(),
                 lang::vm::GcCollector::instance().LiveObjectCount());
#endif
  }
};

AllocTrace g_allocTrace;

// GC stats trace (mem_suite leak localization): env-gated stderr lines
// ("[GCSTATS] ...") sampling live object counts per GcType plus the GC
// heap's OS footprint (slab pages + live malloc-fallback bytes), emitted
// once per collection. Discriminates an accumulating object type from a
// non-GC (malloc) leak and from allocator fragmentation. Zero cost when
// AL_GC_STATS is unset.
struct GcStatsTrace {
  bool on = false;

  GcStatsTrace() { on = std::getenv("AL_GC_STATS") != nullptr; }
};

GcStatsTrace g_gcStats;

}  // namespace

namespace lang {
namespace vm {

// GcCollector thread-local guard state (see gc.h DisableGC comment).
thread_local int GcCollector::t_gcDisableCount = 0;
thread_local bool GcCollector::t_gcDeferred = false;
thread_local std::vector<GcHeader *> GcCollector::t_tempRoots;

// ========== GcCollector method implementations ==========

void GcCollector::FreeObject(GcHeader *obj) {
  // Unlink under the register mutex: GcNew splices run on any worker, and an
  // unguarded unlink racing a splice corrupts the all-objects list (cycles
  // that hang the next mark phase's ClearAllMarks walk). The destructor may
  // cascade GcUnref->FreeObject on children - each takes the mutex for its
  // own unlink, so no recursion on this mutex occurs here.
  {
    std::lock_guard<std::mutex> lock(registerMutex_);
    obj->prev->next = obj->next;
    obj->next->prev = obj->prev;
  }

  size_t size = 0;
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      size = sizeof(Object);
      o->~Object();
      break;
    }
    case GcType_List: {
      auto *a = reinterpret_cast<List *>(obj);
      size = sizeof(List);
      a->~List();
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      size = sizeof(Dict);
      d->~Dict();
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      size = sizeof(Set);
      s->~Set();
      break;
    }
    case GcType_String: {
      auto *gs = reinterpret_cast<GcString *>(obj);
      size = sizeof(GcString);
      gs->~GcString();
      break;
    }
    case GcType_Bytes: {
      auto *gb = reinterpret_cast<GcBytes *>(obj);
      size = sizeof(GcBytes);
      gb->~GcBytes();
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      size = sizeof(HeapFrame);
      hf->~HeapFrame();
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      size = sizeof(ExceptionInfo);
      ex->~ExceptionInfo();
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      size = sizeof(Iterator);
      it->~Iterator();
      break;
    }
    default: {
      return;
    }
  }
  slab_.Free(obj, size);
}

void GcCollector::Collect() {
  SweepPhase();
  AdjustThreshold();
  // Reap upvalues whose refcount reached 0 (no closures and no openUpvalues_
  // chain reference them). This must run AFTER SweepPhase so that captured
  // GC objects held in the upvalue's heapValue Slot - which were marked
  // alive via the all-upvalues trace in GcMarkRoots - are not already freed.
  // The upvalue's heapValue Slot destructor GcUnref's the captured object;
  // if that reaches 0, FreeObject runs on a still-marked object (safe).
  if (vm_ != nullptr) {
    vm_->ReapDeadUpvalues();
  }
  // AL_SLAB_VERIFY=2: validate the shared freelists right after the sweep,
  // when they hold the largest population. Env-gated inside; see gc.h.
  const uint64_t sharedNodes = slab_.VerifySharedFreelists();
  // GC round ring: the crash dump replays the last 32 rounds so the
  // allocator's recent history (freed volume, shared-freelist residency,
  // page growth) is visible at the fault site, not only in pre-crash logs.
  {
    const uint64_t seq = gGcRoundIdx.fetch_add(1, std::memory_order_relaxed) + 1;
    GcRoundRec &rec = gGcRounds[(seq - 1) & 31];
    rec.seq = seq;
    rec.steadyMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
    rec.freed = lastSweepFreed_;
    rec.sharedNodes = sharedNodes;
    rec.pages = slab_.PageCount();
  }
  // AL_SLAB_TRAP=1: return the previous round's trapped (protected) pages to
  // circulation, bounding the trapped memory to one round's free volume.
  slab_.ReleaseTrappedPages();
  // Stats sampling lives at the END of Collect, not in OnAlloc: the walk
  // below takes registerMutex_, but SweepPhase unlinks objects with raw
  // pointer ops OUTSIDE that mutex - a concurrent OnAlloc-triggered walk
  // could traverse a just-unlinked (freed) node. After SweepPhase returns,
  // only mutex-guarded RegisterObject/FreeObject mutations remain, so a
  // mutex-held walk here is safe.
  if (g_gcStats.on) {
    EmitStatsTrace();
  }
#ifdef ALANG_GC_DEBUG
  DumpDiagnostics();
#endif
}

#ifdef ALANG_GC_DEBUG
void GcCollector::DumpDiagnostics() const {
  size_t live = 0;
  size_t tObj = 0, tList = 0, tDict = 0, tSet = 0, tStr = 0, tBytes = 0, tFrame = 0, tEx = 0, tOther = 0;
  for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
    ++live;
    switch (c->type) {
      case GcType_Object:
        ++tObj;
        break;
      case GcType_List:
        ++tList;
        break;
      case GcType_Dict:
        ++tDict;
        break;
      case GcType_Set:
        ++tSet;
        break;
      case GcType_String:
        ++tStr;
        break;
      case GcType_Bytes:
        ++tBytes;
        break;
      case GcType_HeapFrame:
        ++tFrame;
        break;
      case GcType_ExceptionInfo:
        ++tEx;
        break;
      default:
        ++tOther;
        break;
    }
  }
  LOG_D << "[GC-Diag] live=" << live << " (obj=" << tObj << " list=" << tList << " dict=" << tDict << " set=" << tSet
        << " str=" << tStr << " bytes=" << tBytes << " frame=" << tFrame << " ex=" << tEx << " other=" << tOther
        << ") slabPages=" << slab_.PageCount() << " mallocAllocBytes=" << slab_.MallocAllocBytes()
        << " mallocFreeBytes=" << slab_.MallocFreeBytes() << " (allocs=" << slab_.MallocAllocs()
        << " frees=" << slab_.MallocFrees() << ")";
}
#endif  // ALANG_GC_DEBUG

void GcCollector::ReleaseAll() {
  // Free every object on the heap unconditionally. Called by ~VM() after all
  // roots are cleared. Mirrors SweepPhase's multi-phase approach but releases
  // ALL objects (not just unmarked ones). Slab pages are left for OS
  // reclamation at process exit.
  std::vector<GcHeader *> toFree;
  GcHeader *cur = sentinel_.next;
  while (cur != &sentinel_) {
    GcHeader *next = cur->next;
    cur->prev->next = cur->next;
    cur->next->prev = cur->prev;
    cur->prev = cur;
    cur->next = cur;
    toFree.push_back(cur);
    cur = next;
  }
  if (vm_ != nullptr) {
    // Pin all objects' refcounts BEFORE calling finalizers. A finalizer may
    // modify attributes, dropping the last RC reference to another object
    // already in toFree, causing recursive FreeObject during the finalizer
    // pass. Pinning prevents GcUnref from triggering recursive FreeObject.
    for (auto *obj : toFree) {
      obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
    }
    for (auto *obj : toFree) {
      CallFinalizer(obj);
    }
  } else {
    // No vm_: pin anyway so FreeObject destructors are safe.
    for (auto *obj : toFree) {
      obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
    }
  }
  // Clear all child slots BEFORE freeing any object. FreeObject runs the
  // destructors, whose member ~Slot calls GcUnref on whatever GC pointer the
  // slot still holds; toFree is newest-first, so an attribute slot may point
  // at an object freed earlier in the same loop (e.g. a string stored on an
  // older object is freed before the object itself). The pinned refcounts
  // above only stop an unref from re-freeing a live object - they do not
  // make already-freed memory safe to touch. After this pass every slot is
  // kTagMisc and the destructors touch no GC headers. SweepPhase enforces
  // the identical ordering for the same reason.
  for (auto *obj : toFree) {
    ClearChildSlots(obj);
  }
  // Free all objects. Destructors run with pinned refcounts and cleared
  // slots, so:
  //  - NativeFuncExt/CallableExt are released via Slot::~Slot
  //  - GC children's GcUnref is a no-op (refcount stays > 0)
  //  - FlatHashMap/vector/string internal buffers are freed by their dtors
  for (auto *obj : toFree) {
    FreeObject(obj);
  }
}

void GcCollector::SweepPhase() {
  // Collect unmarked objects, unlink them, then clear+free.
  // Must unlink before free because malloc releases memory immediately,
  // so accessing obj->prev/next after free would be use-after-free.
  // Must also clear ALL child slots before freeing ANY object, because
  // destructors call ~Slot which may GcUnref other objects being swept.
  //
  // GcStrings/GcBytes cannot form reference cycles, so refcount > 0 means
  // alive even when unmarked (e.g., held by C++ local variables invisible to
  // GcMarkRoots). Safely skip them.
  //
  // Use the reusable sweepBuffer_ member instead of a local std::vector
  // to avoid malloc/free churn on every sweep. Under ASan, freed buffers
  // go to the quarantine, inflating RSS linearly with sweep count.
  auto &toFree = sweepBuffer_;
  toFree.clear();
  GcHeader *cur = sentinel_.next;
  while (cur != &sentinel_) {
    GcHeader *next = cur->next;
    if (!cur->marked) {
      if (IsInterned(cur) || (cur->type == GcType_String && cur->refcount.load(std::memory_order_relaxed) > 0) ||
          (cur->type == GcType_Bytes && cur->refcount.load(std::memory_order_relaxed) > 0)) {
        cur->marked = false;
      } else {
        cur->prev->next = cur->next;
        cur->next->prev = cur->prev;
        cur->prev = cur;
        cur->next = cur;
        toFree.push_back(cur);
      }
    } else {
      cur->marked = false;
    }
    cur = next;
  }
  // Second pass: decrement the refcount of every GcString child held by a
  // swept container. RC-free (GcUnref -> UnrefChildSlots) already decrements
  // string/bytes children; the sweep path must mirror that so a string/bytes
  // referenced only by a swept container (e.g. a dict literal whose Object
  // wrapper was RC-freed but whose internal Dict container was swept) reaches
  // refcount 0 and becomes collectable instead of leaking forever behind the
  // "GcType_String/GcType_Bytes && refcount > 0" keep-alive rule above.
  for (auto *obj : toFree) {
    DecRefChildStrings(obj);
  }
  // Third pass: collect strings/bytes whose refcount dropped to 0 above.
  // GcStrings/GcBytes hold no GC-managed children, so a single extra pass
  // suffices (no cascading re-collection is required).
  cur = sentinel_.next;
  while (cur != &sentinel_) {
    GcHeader *next = cur->next;
    if ((cur->type == GcType_String || cur->type == GcType_Bytes) && !IsInterned(cur) &&
        cur->refcount.load(std::memory_order_relaxed) == 0) {
      cur->prev->next = cur->next;
      cur->next->prev = cur->prev;
      cur->prev = cur;
      cur->next = cur;
      toFree.push_back(cur);
    }
    cur = next;
  }
  // Pin all objects' refcounts before calling finalizers. A finalizer may modify
  // attributes, dropping the last RC reference to another object already in toFree.
  // Without pinning, GcUnref would recursively FreeObject that object, and the
  // subsequent ClearChildSlots/FreeObject passes would operate on freed memory.
  for (auto *obj : toFree) {
    obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
  }
  // Call __finalize on objects with native C heap resources before clearing slots.
  // This frees native resources (e.g., FsContext for file objects) while the Object's
  // attrs are still intact so the finalizer can read __ctx pointers.
  for (auto *obj : toFree) {
    CallFinalizer(obj);
  }

  // Clear all child slots first so destructors don't trigger GcUnref on freed objects
  for (auto *obj : toFree) {
    ClearChildSlots(obj);
  }
  // Now safely free all objects (destructors won't call GcUnref on already-freed objects)
  for (auto *obj : toFree) {
    FreeObject(obj);
  }
  lastSweepFreed_ = toFree.size();
}

// ========== Crash forensics: slab state, integrity busts, GC round ring ==========
//
// All emitters feed the crash dump (crash_dump.h): they must tolerate signal
// context on the faulting thread - plain reads, no locks, no allocation.

void SlabAllocator::BustNote(uint64_t kind, uint64_t bucket, uint64_t node) {
  SlabBustRec &rec = gSlabBusts[gSlabBustIdx.fetch_add(1, std::memory_order_relaxed) & 7];
  rec.kind = kind;
  rec.bucket = bucket;
  rec.node = node;
  rec.steadyMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Pop-time linkage bust: the poisoned slot itself is mapped (it was a valid
// cache node), so its 64 bytes ARE the writer's fingerprint - dump them via
// the crash-forensics chain instead of faulting blind on the wild value.
void SlabAllocator::BustPopLinkage(int idx, FreeNode *node, FreeNode *next) {
  char buf[256];
  CrashDumpBegin("slab pop-linkage bust (stale write into a thread-cache slot)");
  std::snprintf(buf, sizeof(buf), "[SLABPOP] corrupt thread-cache linkage: bucket=%d handedOut=%p newHead=%p\n", idx,
                reinterpret_cast<void *>(node), reinterpret_cast<void *>(next));
  CrashEmitStr(buf);
  if (node != nullptr) {
    // The poisoned slot is mapped (it was a valid cache node): dump its FULL
    // slot - every surviving byte is the writer's write - plus 64 bytes of
    // each neighbor, then the wild value's own neighborhood (usually
    // unmapped, which itself confirms the shape).
    const size_t slotSize = buckets_[idx].slotSize;
    CrashDumpMemory(reinterpret_cast<uintptr_t>(node), slotSize);
    CrashEmitStr("[CRASH] prev neighbor (first 64 bytes):\n");
    CrashDumpMemory(reinterpret_cast<uintptr_t>(node) - slotSize, 64);
    CrashEmitStr("[CRASH] next neighbor (first 64 bytes):\n");
    CrashDumpMemory(reinterpret_cast<uintptr_t>(node) + slotSize, 64);
    CrashDumpFaultAddress(reinterpret_cast<uintptr_t>(next), 0);
  }
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

// The fast check failed: revalidate against the actual page lists (a page
// carved concurrently makes the relaxed bounds stale - the lists are the
// authority) and bust only on a true violation.
void SlabAllocator::SlowCheckOrBust(int idx, FreeNode *node, FreeNode *next) {
  std::lock_guard<std::mutex> lock(pageMutex_);
  // Authoritative revalidation: the ONLY legitimate fast-check failure is a
  // stale page bound (a concurrently carved page not yet in min/max), so the
  // alignment requirement is re-checked here too - a misaligned pointer is
  // invalid regardless of bounds staleness (the FA-class recurrence slipped a
  // misaligned in-page pointer through a membership-only recheck and busted
  // one pop late).
  auto inBucket = [&](void *p) {
    if (p == nullptr) {
      return true;
    }
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if ((a & 7) != 0) {
      return false;
    }
    for (SlabPage *pg = buckets_[idx].pages; pg != nullptr; pg = pg->next) {
      char *lo = reinterpret_cast<char *>(pg);
      if (a >= reinterpret_cast<uintptr_t>(lo) && a < reinterpret_cast<uintptr_t>(lo) + kSlabPageSize) {
        return true;
      }
    }
    return false;
  };
  if (inBucket(node) && inBucket(next)) {
    return;
  }
  BustNote(5, static_cast<uint64_t>(idx), reinterpret_cast<uint64_t>(next != nullptr ? next : node));
  BustPopLinkage(idx, node, next);
}

// Free-site wild-argument bust: the caller passed a pointer that is not an
// allocation base of this bucket (the FA Join/ScanDir shape - a stale buffer
// pointer read out of freed memory). The controlled dump's backtrace names
// the freeing code, converting the random SEGV into a writer capture.
void SlabAllocator::AsanPoisonRange(void *ptr, size_t bytes) {
#if defined(LANG_ASAN_ACTIVE)
  __asan_poison_memory_region(ptr, bytes);
#else
  (void)ptr;
  (void)bytes;
#endif
}

void SlabAllocator::AsanUnpoisonRange(void *ptr, size_t bytes) {
#if defined(LANG_ASAN_ACTIVE)
  __asan_unpoison_memory_region(ptr, bytes);
#else
  (void)ptr;
  (void)bytes;
#endif
}

bool SlabAllocator::AsanProbeRange(void *ptr, size_t bytes) {
#if defined(LANG_ASAN_ACTIVE)
  return __asan_region_is_poisoned(ptr, bytes) != nullptr;
#else
  (void)ptr;
  (void)bytes;
  return false;
#endif
}

void SlabAllocator::SlowCheckOrBustWild(int idx, void *ptr, size_t size) {
  std::lock_guard<std::mutex> lock(pageMutex_);
  auto inBucket = [&](void *p) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if ((a & 7) != 0) {
      return false;
    }
    for (SlabPage *pg = buckets_[idx].pages; pg != nullptr; pg = pg->next) {
      char *lo = reinterpret_cast<char *>(pg);
      if (a >= reinterpret_cast<uintptr_t>(lo) && a < reinterpret_cast<uintptr_t>(lo) + kSlabPageSize) {
        return true;
      }
    }
    return false;
  };
  if (inBucket(ptr)) {
    return;
  }
  BustNote(8, static_cast<uint64_t>(idx), reinterpret_cast<uint64_t>(ptr));
  std::fprintf(stderr, "[SLABWILD] wild free: ptr=%p bucket=%d size=%zu\n", ptr, idx, size);
  std::fflush(stderr);
  *(volatile int *)0 = 0;
}

// The calling thread's own cache chains: every node must live inside its
// bucket's slab pages, the chain must terminate within capacity, and the
// walked length must match the lockstep lens[] counter (a mismatch means a
// corrupted link or an accounting bug - both corruption signals). See the
// declaration in gc.h for why this residency needs its own walk.
void SlabAllocator::VerifyThreadCaches() {
  FreeNode **cache = ThreadCache();
  uint32_t *lens = CacheLen();
  std::vector<std::pair<char *, char *>> ranges;
  std::lock_guard<std::mutex> lock(pageMutex_);
  for (size_t i = 0; i < buckets_.size(); ++i) {
    if (cache[i] == nullptr) {
      continue;
    }
    Bucket &b = buckets_[i];
    const size_t capacity = b.pageCount.load(std::memory_order_relaxed) * b.slotsPerPage + 1;
    ranges.clear();
    for (SlabPage *p = b.pages; p != nullptr; p = p->next) {
      char *lo = reinterpret_cast<char *>(p);
      ranges.emplace_back(lo, lo + kSlabPageSize);
    }
    std::sort(ranges.begin(), ranges.end());
    size_t n = 0;
    for (FreeNode *node = cache[i]; node != nullptr; node = node->next) {
      auto *np = reinterpret_cast<char *>(node);
      auto it = std::upper_bound(ranges.begin(), ranges.end(), np,
                                 [](char *v, const std::pair<char *, char *> &r) { return v < r.first; });
      bool inBucket = it != ranges.begin() && np < (it - 1)->second;
      if (!inBucket || n >= capacity) {
        BustNote(3, i, reinterpret_cast<uint64_t>(node));
        std::fprintf(stderr,
                     "[SLABCACHE] corrupt thread cache: bucket=%zu slotSize=%zu node=%p inBucket=%d walked=%zu "
                     "capacity=%zu lens=%u\n",
                     i, b.slotSize, reinterpret_cast<void *>(node), inBucket ? 1 : 0, n, capacity, lens[i]);
        std::fflush(stderr);
        *(volatile int *)0 = 0;
      }
      ++n;
    }
    if (n != lens[i]) {
      BustNote(3, i, reinterpret_cast<uint64_t>(cache[i]));
      std::fprintf(stderr, "[SLABCACHE] thread cache lens mismatch: bucket=%zu walked=%zu lens=%u\n", i, n, lens[i]);
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
  }
}

void SlabAllocator::EmitCrashTrace() {
  char buf[256];
  // Recent ops ring (the faulting thread's last 16 slab operations, oldest
  // first) - shows the alloc/free sequence that led into the fault.
  const uint32_t seq = OpRingSeq();
  lang::vm::CrashEmitStr("[CRASH] slab ops (last 16, oldest first):\n");
  for (size_t i = 0; i < kOpRingSize; ++i) {
    const SlabOpTrace &t = OpRing()[(seq + i) % kOpRingSize];
    std::snprintf(buf, sizeof(buf), "[CRASH]  op=%s bucket=%llu node=0x%016llx reqSize=%llu\n",
                  SlabOpName(static_cast<uint64_t>(t.op)), (unsigned long long)t.bucket, (unsigned long long)t.node,
                  (unsigned long long)t.reqSize);
    lang::vm::CrashEmitStr(buf);
  }
  uint32_t *lens = CacheLen();
  std::snprintf(buf, sizeof(buf), "[CRASH] thread cache lens: [%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]\n", lens[0],
                lens[1], lens[2], lens[3], lens[4], lens[5], lens[6], lens[7], lens[8], lens[9], lens[10], lens[11]);
  lang::vm::CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[CRASH] slab trap: %zu page(s) currently mprotect-read-only\n",
                protectedPages_.size());
  lang::vm::CrashEmitStr(buf);
  for (size_t i = 0; i < buckets_.size(); ++i) {
    Bucket &b = buckets_[i];
    if (b.pageCount.load(std::memory_order_relaxed) == 0) {
      continue;
    }
    // Freelist head is an unlocked read (diagnostic only, may be torn); the
    // chain itself is deliberately NOT walked here - that is what faulted.
    std::snprintf(buf, sizeof(buf), "[CRASH] slab bucket %zu: slotSize=%zu pages=%zu freelistHead=%p (unlocked)\n", i,
                  b.slotSize, b.pageCount.load(std::memory_order_relaxed), (void *)b.freelist);
    lang::vm::CrashEmitStr(buf);
  }
}

void EmitSlabCrashTrace() { GcCollector::instance().slab().EmitCrashTrace(); }

void EmitGcRoundCrashTrace() {
  char buf[160];
  const uint64_t end = gGcRoundIdx.load(std::memory_order_relaxed);
  const uint64_t start = end > 32 ? end - 32 : 0;
  if (start == end) {
    lang::vm::CrashEmitStr("[CRASH] gc rounds: (none collected yet)\n");
  } else {
    lang::vm::CrashEmitStr("[CRASH] gc rounds (oldest first):\n");
    for (uint64_t i = start; i < end; ++i) {
      const GcRoundRec &r = gGcRounds[i & 31];
      std::snprintf(buf, sizeof(buf), "[CRASH]  seq=%llu t=%lldms freed=%llu sharedNodes=%llu pages=%llu\n",
                    (unsigned long long)r.seq, (long long)r.steadyMs, (unsigned long long)r.freed,
                    (unsigned long long)r.sharedNodes, (unsigned long long)r.pages);
      lang::vm::CrashEmitStr(buf);
    }
  }
  const uint64_t bustEnd = gSlabBustIdx.load(std::memory_order_relaxed);
  const uint64_t bustStart = bustEnd > 8 ? bustEnd - 8 : 0;
  if (bustStart == bustEnd) {
    lang::vm::CrashEmitStr("[CRASH] slab busts: none recorded\n");
  } else {
    lang::vm::CrashEmitStr("[CRASH] slab busts (integrity guards, oldest first):\n");
    for (uint64_t i = bustStart; i < bustEnd; ++i) {
      const SlabBustRec &r = gSlabBusts[i & 7];
      std::snprintf(buf, sizeof(buf), "[CRASH]  bust=%s bucket=%llu node=0x%016llx t=%lldms\n", SlabBustName(r.kind),
                    (unsigned long long)r.bucket, (unsigned long long)r.node, (long long)r.steadyMs);
      lang::vm::CrashEmitStr(buf);
    }
  }
}

void GcCollector::MarkPush(GcHeader *obj) {
  if (obj == nullptr || obj->marked) {
    return;
  }
  obj->marked = true;
  markStack_.push_back(obj);
}

// Drain the deferred mark worklist. Closure upvalues (CallableExt is not
// GC-managed) are handled with a parallel pending stack: the traceInProgress
// flag cannot guard cycles under deferred marking, so each callable is
// processed once (its upvalue slots re-push objects; re-pushes of the same
// callable are drops because the pending set is drained before re-adding...
// simple approach: a callable already on the stack is skipped via its
// traceInProgress flag set for the duration of the drain).
void GcCollector::DrainMarkStack() {
  // Unified drain: object children and closure upvalues feed each other, so
  // both stacks drain until empty. A callable already processed during this
  // drain is skipped via traceInProgress (closure upvalue cycles: A's
  // upvalues reference B, B's reference A); the flags reset at the end.
  std::vector<CallableExt *> processed;
  while (!markStack_.empty() || !markCallableStack_.empty()) {
    if (!markStack_.empty()) {
      GcHeader *obj = markStack_.back();
      markStack_.pop_back();
      MarkProcessOne(obj);
      continue;
    }
    CallableExt *ext = markCallableStack_.back();
    markCallableStack_.pop_back();
    if (ext->traceInProgress || ext->upvalues == nullptr) {
      continue;
    }
    ext->traceInProgress = true;
    processed.push_back(ext);
    for (int i = 0; i < ext->upvalueCount; ++i) {
      Upvalue *uv = ext->upvalues[i];
      if (uv == nullptr) {
        continue;
      }
      if (uv->isClosed) {
        MarkPushSlot(uv->heapValue);
      } else if (uv->stackPtr != nullptr) {
        MarkPushSlot(*uv->stackPtr);
      }
    }
  }
  for (auto *ext : processed) {
    ext->traceInProgress = false;
  }
}

// Slot-aware push: heap pointers queue for marking; closure slots queue the
// callable for deferred upvalue processing (mirrors TraceSlot's contract).
void GcCollector::MarkPushSlot(const Slot &slot) {
  if (auto *h = slot.GcPtr()) {
    MarkPush(h);
    return;
  }
  SlotType st = slot.Type();
  if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
    CallableExt *ext = slot.GetCallable();
    if (ext != nullptr && ext->upvalues != nullptr) {
      markCallableStack_.push_back(ext);
    }
  }
}

void GcCollector::TraceSlot(const Slot &slot) {
  if (auto *h = slot.GcPtr()) {
    MarkPush(h);
    return;
  }
  // Closures are NOT GC-managed (refcounted), but their upvalues can reference
  // GC objects. GcMarkRoots only traces open upvalues on the VM's openUpvalues_
  // chain; once a capturing frame returns its upvalues close and leave that
  // chain, so captured non-string objects (Dict/List/Object) become invisible
  // to marking and get swept while the closure still references them. That
  // dangling reference leads to a double-free and slab freelist corruption
  // (segfault in SlabAllocator::Alloc). Queue the callable for deferred
  // upvalue processing in DrainMarkStack (traceInProgress cannot guard cycles
  // under deferred marking, so the drain processes each queued callable once).
  SlotType st = slot.Type();
  if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
    CallableExt *ext = slot.GetCallable();
    if (ext != nullptr && ext->upvalues != nullptr) {
      markCallableStack_.push_back(ext);
    }
  }
}

void GcCollector::TraceObject(GcHeader *obj) { MarkPush(obj); }

// Process one object off the mark worklist: mark it and push its children.
// Deferred marking (explicit worklist instead of recursion) keeps the mark
// phase safe for arbitrarily deep object graphs - the parallel runtime can
// legitimately build chains thousands of levels deep (e.g. module-var slots
// holding coroutine handles across an iteration loop), which overflowed the
// 8MB main-stack when marking recursed.
void GcCollector::MarkProcessOne(GcHeader *obj) {
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      for (auto it = o->attrs.begin(); it != o->attrs.end(); ++it) {
        MarkPushSlot(it.Value());
      }
      for (auto &v : o->flatAttrs) {
        MarkPushSlot(v);
      }
      if (o->listData != nullptr) {
        MarkPush(&o->listData->header);
      }
      if (o->dictData != nullptr) {
        MarkPush(&o->dictData->header);
      }
      if (o->setData != nullptr) {
        MarkPush(&o->setData->header);
      }
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        MarkPushSlot(e);
      }
      break;
    }
    case GcType_Dict: {
      reinterpret_cast<Dict *>(obj)->entries.ForEach([this](const Slot &key, Slot &value) {
        MarkPushSlot(key);
        MarkPushSlot(value);
      });
      break;
    }
    case GcType_Set: {
      for (const Slot &m : reinterpret_cast<Set *>(obj)->members) {
        MarkPushSlot(m);
      }
      break;
    }
    case GcType_String: {
      break;  // No children to trace
    }
    case GcType_Bytes: {
      break;  // No children to trace
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      MarkPushSlot(hf->retainedClosure);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          MarkPushSlot(s);
        }
        for (auto &s : f.vars) {
          MarkPushSlot(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            MarkPushSlot(s);
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            MarkPushSlot(sv);
          }
        }
        if (f.moduleObject != nullptr) {
          MarkPush(reinterpret_cast<GcHeader *>(f.moduleObject));
        }
      }
      MarkPushSlot(hf->result);
      MarkPushSlot(hf->thrownValue);
      // Parked result observers are reachable only through this frame's
      // waiter list (MnParkForResult registers them in no scheduler queue
      // and no park registry); without this trace the sweep frees them
      // mid-wait regardless of refcount.
      for (auto *waiter : hf->resultWaiters) {
        MarkPush(reinterpret_cast<GcHeader *>(waiter));
      }
      Upvalue *uv = hf->openUpvalues;
      while (uv != nullptr) {
        if (uv->isClosed) {
          MarkPushSlot(uv->heapValue);
        }
        uv = uv->next;
      }
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      MarkPushSlot(ex->payload);
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        MarkPush(it->container);
      }
      for (auto &s : it->slots) {
        MarkPushSlot(s);
      }
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::EnableGC() {
  --t_gcDisableCount;
  // Do NOT run deferred Collect here. The caller may still hold GC objects
  // in C++ locals (e.g. a return value not yet stored on the VM stack).
  // The deferred state (t_gcDeferred) persists; the next OnAlloc() outside
  // the guard will fire Collect when the result is safely rooted.
}

void GcCollector::OnAlloc() {
  if (g_allocTrace.on) {
    g_allocTrace.MaybeEmit();
  }
  if (allocCount_.fetch_add(1, std::memory_order_relaxed) + 1 >= threshold()) {
    if (t_gcDisableCount > 0) {
      t_gcDeferred = true;
    } else {
      if (vm_ != nullptr) {
        // VM-owned decision: legacy inline collection on the single worker;
        // parallel runtime requests a safepoint barrier instead.
        vm_->HandleGcThreshold();
      } else {
        Collect();
      }
      allocCount_.store(0, std::memory_order_relaxed);
    }
  }
}

void GcCollector::DeferFree(GcHeader *h) {
  std::lock_guard<std::mutex> lock(deferMutex_);
  deferredFrees_.push_back(h);
}

void GcCollector::EndSweep() {
  std::vector<GcHeader *> pending;
  {
    std::lock_guard<std::mutex> lock(deferMutex_);
    pending.swap(deferredFrees_);
    sweeping_.store(false, std::memory_order_release);
  }
  // Drain deferred frees now that the sweep no longer iterates the
  // all-objects list. Each entry's refcount already reached zero; a pinned
  // entry (0x7FFFFFFF family) is skipped by the same zero-check the inline
  // path uses.
  for (auto *h : pending) {
    if (h->refcount.load(std::memory_order_relaxed) != 0) {
      continue;
    }
    CallFinalizer(h);
    UnrefChildSlots(h);
    // No manual unlink: FreeObject unlinks under the register mutex (the
    // old unlink here double-unlinked with FreeObject's own).
    FreeObject(h);
  }
}

void GcCollector::AdjustThreshold() {
  if (fixedMode_) {
    return;
  }
  // Count live objects remaining after sweep
  int liveCount = 0;
  GcHeader *cur = sentinel_.next;
  while (cur != &sentinel_) {
    ++liveCount;
    cur = cur->next;
  }
  // Adaptive heuristic: next threshold scales with live object count.
  // liveCount * growthFactor naturally handles both patterns:
  //   - RC-heavy: few live objects → low threshold → frequent but cheap GC
  //   - GC-heavy: many live objects → high threshold → infrequent but thorough GC
  // Using liveCount as the base (not current threshold) prevents exponential
  // growth that would allow huge memory peaks between GC cycles.
  gcThreshold_ = static_cast<int>(liveCount * growthFactor_);
  // Ensure threshold never drops below a minimum to prevent runaway GC
  if (gcThreshold_ < 100) {
    gcThreshold_ = 100;
  }
}

void SlabAllocator::DumpBucketPages() {
  static constexpr size_t kSizes[] = {64, 96, 128, 176, 256, 384, 512, 768, 1024, 2048, 4096, 8192};
  static const bool depthOn = std::getenv("AL_SLAB_DEPTH") != nullptr;
  std::fprintf(stderr, "[GCPAGES]");
  for (size_t i = 0; i < buckets_.size(); ++i) {
    std::fprintf(stderr, " b%zu=%zu", kSizes[i], buckets_[i].pageCount.load(std::memory_order_relaxed));
    if (depthOn) {
      // Shared-freelist depth + this thread's private cache length. Slot
      // conservation across a GC round (live set flat) but growing page
      // counts means freed slots are stranded somewhere: a deep shared
      // freelist points at refill starvation, a deep private cache at a
      // thread that stopped allocating, and both near zero at slots lost
      // to chain corruption.
      size_t depth = 0;
      uint32_t cacheLen = CacheLen()[i];
      {
        std::lock_guard<std::mutex> lock(pageMutex_);
        for (FreeNode *n = buckets_[i].freelist; n != nullptr; n = n->next) {
          ++depth;
        }
      }
      std::fprintf(stderr, "(f=%zu,c=%u)", depth, cacheLen);
    }
  }
  std::fprintf(stderr, "\n");
}

void GcCollector::EmitStatsTrace() {
  // Sampling dump under the register mutex: GcNew may run on worker threads
  // concurrently, so the all-objects walk must not race a splice/unlink.
  std::lock_guard<std::mutex> lock(registerMutex_);
  size_t live = 0;
  size_t tObj = 0, tList = 0, tDict = 0, tSet = 0, tStr = 0, tBytes = 0, tFrame = 0, tEx = 0, tIt = 0, tOther = 0;
  for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
    ++live;
    switch (c->type) {
      case GcType_Object:
        ++tObj;
        break;
      case GcType_List:
        ++tList;
        break;
      case GcType_Dict:
        ++tDict;
        break;
      case GcType_Set:
        ++tSet;
        break;
      case GcType_String:
        ++tStr;
        break;
      case GcType_Bytes:
        ++tBytes;
        break;
      case GcType_HeapFrame:
        ++tFrame;
        break;
      case GcType_ExceptionInfo:
        ++tEx;
        break;
      case GcType_Iterator:
        ++tIt;
        break;
      default:
        ++tOther;
        break;
    }
  }
  std::fprintf(stderr,
               "[GCSTATS] live=%zu obj=%zu list=%zu dict=%zu set=%zu str=%zu bytes=%zu frame=%zu ex=%zu it=%zu "
               "other=%zu slabPages=%zu mallocLive=%zu\n",
               live, tObj, tList, tDict, tSet, tStr, tBytes, tFrame, tEx, tIt, tOther, slab_.PageCount(),
               slab_.MallocAllocBytes() - slab_.MallocFreeBytes());
  slab_.DumpBucketPages();
}

void GcCollector::UnrefChildSlots(GcHeader *obj) {
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      if (vm_ != nullptr) {
        vm_->UnregisterSyncPayload(o);
      }
      o->attrs.ForEach([](uint32_t key, Slot &val) {
        GcHeader *h = val.GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(val);
      });
      for (auto &v : o->flatAttrs) {
        GcHeader *h = v.GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(v);
      }
      o->listData = nullptr;
      o->dictData = nullptr;
      o->setData = nullptr;
      if (o->generatorHf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(o->generatorHf));
        o->generatorHf = nullptr;
      }
      if (o->waitData != nullptr) {
        delete o->waitData;
        o->waitData = nullptr;
      }
      if (o->scopeData != nullptr) {
        // Sweep-time release: drop the scope's child pins, then the payload.
        for (auto *hf : o->scopeData->children) {
          GcUnref(reinterpret_cast<GcHeader *>(hf));
        }
        delete o->scopeData;
        o->scopeData = nullptr;
      }
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        GcHeader *h = e.GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(e);
      }
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      d->entries.ForEach([&](const Slot &key, Slot &value) {
        GcHeader *kh = const_cast<Slot &>(key).GcPtr();
        GcHeader *vh = value.GcPtr();
        if (kh != nullptr && !IsInterned(kh) && (kh->type == GcType_String || kh->type == GcType_Bytes) &&
            kh->refcount.load(std::memory_order_relaxed) > 0) {
          kh->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        if (vh != nullptr && !IsInterned(vh) && (vh->type == GcType_String || vh->type == GcType_Bytes) &&
            vh->refcount.load(std::memory_order_relaxed) > 0) {
          vh->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(const_cast<Slot &>(key));
        Slot::ReleaseAndClear(value);
      });
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      for (const Slot &m : s->members) {
        GcHeader *h = const_cast<Slot &>(m).GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(const_cast<Slot &>(m));
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        GcHeader *h = it->container;
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        if (h != nullptr && h->type == GcType_HeapFrame) {
          GcUnref(h);
        }
      }
      for (auto &s : it->slots) {
        GcHeader *h = s.GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(s);
      }
      it->container = nullptr;
      break;
    }
    case GcType_String: {
      break;
    }
    case GcType_Bytes: {
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          GcHeader *h = s.GcPtr();
          if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
              h->refcount.load(std::memory_order_relaxed) > 0) {
            h->refcount.fetch_sub(1, std::memory_order_relaxed);
          }
          Slot::ReleaseAndClear(s);
        }
        for (auto &s : f.vars) {
          GcHeader *h = s.GcPtr();
          if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
              h->refcount.load(std::memory_order_relaxed) > 0) {
            h->refcount.fetch_sub(1, std::memory_order_relaxed);
          }
          Slot::ReleaseAndClear(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            GcHeader *h = s.GcPtr();
            if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
                h->refcount.load(std::memory_order_relaxed) > 0) {
              h->refcount.fetch_sub(1, std::memory_order_relaxed);
            }
            Slot::ReleaseAndClear(const_cast<Slot &>(s));
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            GcHeader *h = sv.GcPtr();
            if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
                h->refcount.load(std::memory_order_relaxed) > 0) {
              h->refcount.fetch_sub(1, std::memory_order_relaxed);
            }
            Slot::ReleaseAndClear(sv);
          }
        }
      }
      {
        GcHeader *h = hf->result.GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(hf->result);
      }
      {
        GcHeader *h = hf->thrownValue.GcPtr();
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
        Slot::ReleaseAndClear(hf->thrownValue);
      }
      break;
    }
    case GcType_ExceptionInfo: {
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::DecRefChildStrings(GcHeader *obj) {
  auto decRef = [](const Slot &s) {
    GcHeader *h = const_cast<Slot &>(s).GcPtr();
    if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
        h->refcount.load(std::memory_order_relaxed) > 0) {
      h->refcount.fetch_sub(1, std::memory_order_relaxed);
    }
  };
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      o->attrs.ForEach([&](uint32_t, Slot &val) { decRef(val); });
      for (auto &v : o->flatAttrs) {
        decRef(v);
      }
      // Do NOT recurse into listData/dictData/setData: those containers are
      // tracked as their own GC objects and are swept (and string-decremented)
      // independently in the same cycle when unreachable.
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        decRef(e);
      }
      break;
    }
    case GcType_Dict: {
      reinterpret_cast<Dict *>(obj)->entries.ForEach([&](const Slot &key, Slot &value) {
        decRef(key);
        decRef(value);
      });
      break;
    }
    case GcType_Set: {
      for (const Slot &m : reinterpret_cast<Set *>(obj)->members) {
        decRef(m);
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        GcHeader *h = it->container;
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
      }
      for (auto &s : it->slots) {
        decRef(s);
      }
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          decRef(s);
        }
        for (auto &s : f.vars) {
          decRef(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            decRef(s);
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            decRef(sv);
          }
        }
      }
      decRef(hf->result);
      decRef(hf->thrownValue);
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::ClearChildSlots(GcHeader *obj) {
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      if (vm_ != nullptr) {
        vm_->UnregisterSyncPayload(o);
      }
      o->attrs.ForEach([](uint32_t key, Slot &val) { Slot::ReleaseAndClear(val); });
      for (auto &v : o->flatAttrs) {
        Slot::ReleaseAndClear(v);
      }
      o->listData = nullptr;
      o->dictData = nullptr;
      o->setData = nullptr;
      if (o->generatorHf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(o->generatorHf));
        o->generatorHf = nullptr;
      }
      if (o->waitData != nullptr) {
        delete o->waitData;
        o->waitData = nullptr;
      }
      if (o->scopeData != nullptr) {
        // Pre-free clear: children are being swept; drop the scope's pins
        // without running child unref chains.
        for (auto *hf : o->scopeData->children) {
          GcUnref(reinterpret_cast<GcHeader *>(hf));
        }
        delete o->scopeData;
        o->scopeData = nullptr;
      }
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        Slot::ReleaseAndClear(e);
      }
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      d->entries.ForEach([](const Slot &key, Slot &value) {
        Slot::ReleaseAndClear(const_cast<Slot &>(key));
        Slot::ReleaseAndClear(value);
      });
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      for (const Slot &m : s->members) {
        Slot::ReleaseAndClear(const_cast<Slot &>(m));
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      for (auto &s : it->slots) {
        Slot::ReleaseAndClear(s);
      }
      it->slots.clear();
      if (it->container != nullptr && it->container->type == GcType_HeapFrame) {
        GcUnref(it->container);
      }
      it->container = nullptr;
      break;
    }
    case GcType_String: {
      break;
    }
    case GcType_Bytes: {
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          Slot::ReleaseAndClear(s);
        }
        for (auto &s : f.vars) {
          Slot::ReleaseAndClear(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            Slot::ReleaseAndClear(const_cast<Slot &>(s));
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            Slot::ReleaseAndClear(sv);
          }
        }
      }
      Slot::ReleaseAndClear(hf->result);
      Slot::ReleaseAndClear(hf->thrownValue);
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      Slot::ReleaseAndClear(ex->payload);
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::CallFinalizer(GcHeader *obj) {
  if (obj->type != GcType_Object) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(obj);
  auto *found = o->attrs.Find(vm_->InternName("__finalize"));
  if (found != nullptr && found->Type() == SlotNativeFunc) {
    auto *nf = found->GetNativeFunc();
    auto nativeFunc = reinterpret_cast<LangNativeFunc>(nf->func);
    auto *apiStruct = static_cast<LangModuleApi *>(nf->api);
    // nf->api is the module's SHARED api struct: parallel workers hold cached
    // shallow clones of it, and any thread may be entering a native call while
    // this finalizer runs. Never mutate the shared struct here - a worker's
    // next native call would observe heapFrame == nullptr or a stale
    // namespaceObj pointing at this dying object (UAF after the sweep frees
    // it). Run the finalizer on this thread's own clone and restore its
    // per-call fields afterwards so sequential finalizers stay isolated.
    auto *api = vm_->CloneApiForThread(apiStruct);
    void *savedHeapFrame = api->heapFrame;
    void *savedResumeContext = api->resumeContext;
    void *savedNamespaceObj = api->namespaceObj;
    api->heapFrame = nullptr;
    api->resumeContext = nullptr;
    api->namespaceObj = o;
    LangSlot args[1];
    // GcGuard prevents a re-entrant sweep if the finalizer allocates GC
    // objects (OnAlloc fires Collect when gcDisableCount_ == 0), which
    // would corrupt the sweep iteration we are currently inside.
    GcGuard _g;
    try {
      nativeFunc(api, args, 0);
    } catch (...) {
      api->heapFrame = savedHeapFrame;
      api->resumeContext = savedResumeContext;
      api->namespaceObj = savedNamespaceObj;
      throw;
    }
    api->heapFrame = savedHeapFrame;
    api->resumeContext = savedResumeContext;
    api->namespaceObj = savedNamespaceObj;
  }
}

}  // namespace vm
}  // namespace lang