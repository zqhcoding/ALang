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

// GC root registration: frame-stack tracing, the full root walk
// (GcMarkRoots) and the allocation-threshold hook, extracted verbatim
// from vm.cc.
#include "vm/vm.h"
#include "common/logger.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <vector>

namespace lang {
namespace vm {

void VM::TraceFrameStack(GcCollector &gc, std::vector<Frame> &stack) {
  for (size_t i = 0; i < stack.size(); ++i) {
    auto &f = stack[i];
    for (auto &v : f.vars) {
      gc.TraceSlot(v);
    }
    for (auto &s : f.slots) {
      gc.TraceSlot(s);
    }
    if (f.names) {
      for (auto &[_, s] : *f.names) {
        gc.TraceSlot(s);
      }
    }
    if (f.savedVars != nullptr) {
      for (auto &sv : *f.savedVars) {
        gc.TraceSlot(sv);
      }
    }
    if (f.moduleObject != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(f.moduleObject));
    }
  }
}

void VM::GcMarkRoots() {
  auto &gc = GcCollector::instance();

  // Clear all marks before tracing. GcNew sets marked=true on every freshly
  // allocated object (a stale guard); without this clear, those objects appear
  // "already marked" to TraceObject (which early-returns on marked objects),
  // so SweepPhase treats them as alive even when unreachable. The net effect
  // was that nothing allocated since the last sweep was freed on the *next*
  // sweep - cycles accumulated across the whole program when only one GC fired
  // (e.g. gc_cycle_basic). With this clear, mark-sweep behaves correctly:
  // only roots reachable from the stack/frames/modules end up marked, and
  // unreachable new objects are freed. C++-local GC temporaries are protected
  // by GcGuard (GC is deferred while a guard is active) or, for the
  // list/set/dict intrinsics, by temporary root registration (traced below);
  // any temporary not covered by either is a latent UAF bug that marked=true
  // was masking.
  gc.ClearAllMarks();

  // 2. Temporary C++-local roots (objects created by the list/set/dict
  //    intrinsics before they are pushed onto the operand stack). The
  //    registry is shared across threads: the barrier collector must see
  //    registrations made by OTHER parked executors/pool threads too
  //    (e.g. a sorted() key comparator parked mid-callback on another
  //    executor - a thread_local registry made those temporaries invisible
  //    here and the sweep freed them under the parked owner).
  std::vector<GcHeader *> tempRoots = gc.SnapshotTempRoots();
  for (GcHeader *t : tempRoots) {
    gc.TraceObject(t);
  }

  // 1. All frames in E().frameStack_, not just [0, E().frameDepth_). Frames at
  //    [E().frameDepth_, size()) are stale: PopFrame and exception unwind leave
  //    them in place without clearing their vars/slots. SweepPhase frees
  //    unmarked non-string objects regardless of refcount, so a stale frame
  //    holding the only reference to an object would let the sweep free it
  //    before PushFrame's reset GcUnrefs the slot - a use-after-free. Tracing
  //    all frames (like the HeapFrame trace in gc.cc already does for hf->stack)
  //    keeps stale-frame references marked and safe. Stale slots are released
  //    when the frame is reused (PushFrame clears vars/slots). Never-used
  //    default-constructed frames (empty vars/slots, null pointers) are safe.
  TraceFrameStack(gc, E().frameStack_);

  // 1b. Saved main stack during coroutine execution (GC safety)
  //     Same stale-frame rationale as section 1: trace all frames, not just
  //     [0, coroSavedDepth_).
  if (E().coroSavedStack_ != nullptr) {
    TraceFrameStack(gc, *E().coroSavedStack_);
  }

  // 1c. Parallel-runtime roots: scheduler-owned runnable coroutines and every
  //     registered worker executor's live state. Workers are parked at the
  //     safepoint barrier while this runs, so their frame stacks are stable.
  //     A parked worker's saved main stack (coroSavedStack_) and thrown slot
  //     hold GC references exactly like the main thread's.
  if (sched_ != nullptr) {
    {
      std::lock_guard<std::mutex> lock(sched_->mu_);
      for (auto *hf : sched_->globalQueue_) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
      }
      for (auto &dq : sched_->localQueues_) {
        for (auto *hf : dq) {
          gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
        }
      }
      for (auto *hf : sched_->inFlightDrives_) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
      }
    }
    for (auto *we : RegisteredExecs()) {
      TraceFrameStack(gc, we->frameStack_);
      if (we->coroSavedStack_ != nullptr) {
        TraceFrameStack(gc, *we->coroSavedStack_);
      }
      gc.TraceSlot(we->thrownValue_);
      gc.TraceSlot(we->coroExceptionValue_);
      if (we->currentCoro_ != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(we->currentCoro_));
      }
    }
    // The main thread's executor (execDefault_) is never registered in
    // sched_->execs_ (only MnWorkerLoop registers); a worker collector must
    // trace it the same way: main can sit at the safepoint barrier mid-
    // nested-drive with live frames in its exec (a native callback
    // re-entering ALang observes .result and pumps), and its currentCoro_
    // may be a frame popped from every queue mid-slice.
    TraceFrameStack(gc, execDefault_.frameStack_);
    if (execDefault_.coroSavedStack_ != nullptr) {
      TraceFrameStack(gc, *execDefault_.coroSavedStack_);
    }
    gc.TraceSlot(execDefault_.thrownValue_);
    gc.TraceSlot(execDefault_.coroExceptionValue_);
    if (execDefault_.currentCoro_ != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(execDefault_.currentCoro_));
    }
    // Pool-thread execs (chunk callbacks etc.): their frames hold live GC
    // references while a native call drives ALang code on a pool thread.
    std::lock_guard<std::mutex> poolLock(poolExecMutex_);
    for (auto *pe : poolExecs_) {
      TraceFrameStack(gc, pe->frameStack_);
      if (pe->coroSavedStack_ != nullptr) {
        TraceFrameStack(gc, *pe->coroSavedStack_);
      }
      gc.TraceSlot(pe->thrownValue_);
      gc.TraceSlot(pe->coroExceptionValue_);
      if (pe->currentCoro_ != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(pe->currentCoro_));
      }
    }
  }

  // 2. Module cache
  for (auto &[_, s] : moduleCache_) {
    gc.TraceSlot(s);
  }

  // 2a. Class-init var snapshots (Code::cachedClassInitVars): the snapshots
  // own strong refs to the attr-initializer values (lists/dicts/sets built
  // by the class init bytecode) and are held in C++ memory the graph walk
  // does not otherwise reach. Untraced, those values graded unmarked every
  // round (the mark-root-invisible family downstream).
  for (auto &cd : codes_) {
    if (cd.cachedClassInitVars == nullptr) {
      continue;
    }
    const auto *snapVars = static_cast<const std::vector<Slot> *>(cd.cachedClassInitVars);
    for (const Slot &snapVar : *snapVars) {
      gc.TraceSlot(snapVar);
    }
  }

  // 2b. Native module cache - trace namespace objects
  for (auto &[_, entry] : nativeModuleCache_) {
    if (entry.namespaceObj != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(entry.namespaceObj));
    }
  }

  // 3. Upvalue heap values
  // Open upvalues (in the E().openUpvalues_ chain) point to live frame vars which
  // are already traced via the frame walk above. Closed upvalues are NOT in
  // the chain (CloseUpvaluesForFrame unlinks them) but still hold a captured
  // GC reference in heapValue. Walk the all-upvalues list to trace captured
  // values held by closed upvalues; without this, a closed upvalue whose
  // closure was freed would let the GC sweep free its captured object while
  // the upvalue's heapValue Slot still references it, leaving a dangling
  // pointer that corrupts the slab freelist when the upvalue is later reaped.
  upvaluePool_.ForEachUpvalue([&gc](Upvalue *uv) {
    if (uv->isClosed) {
      gc.TraceSlot(uv->heapValue);
    }
  });

  // 4. Thrown/coroutine exception values
  gc.TraceSlot(E().thrownValue_);
  gc.TraceSlot(E().coroExceptionValue_);

  // 5. Coroutine queues - trace all HeapFrame entries
  DrainPendingWakes();
  for (auto *hf : readyQueue_) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines submitted by pool execs that the coordinator has not merged
  // into readyQueue_ yet (single-worker RunFunctionToCompletion handoff).
  {
    std::lock_guard<std::mutex> lock(externalSubmitMutex_);
    for (auto *hf : externalSubmitCoros_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }
  for (auto *hf : CopyStdinBlockedCoros()) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines parked on cooperative stdout (full-buffer parks and
  // write-ownership waiters) are reachable only from these lists; without
  // tracing, a GC cycle while a coroutine is parked would sweep it. The
  // snapshots are NON-destructive: a swap-out here would unpin every parked
  // writer for the rest of the cycle and empty the drain registry.
  for (auto *hf : CopyStdoutBlockedCoros()) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    for (auto *hf : stdoutLockWaiters_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }
  // Coroutines parked on a native wait (CoroBlock/CoroBlockWithCleanup) with
  // no other reference - e.g. a bare `co { s.serve() }` whose handle was
  // discarded - are kept alive by the parked-coroutine pins (see
  // ParkNativeCoros); trace them so a mark-sweep cycle mid-wait never frees
  // a frame that a wakeup or teardown will still touch.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }

  // 6. Interned strings in string pool
  stringPool_.GcTraceAll();

  // 7. Trace hook function (sys.setTrace)
  gc.TraceSlot(traceHook_);

  // 8. Debug callback function (debug module)
  gc.TraceSlot(debugCallback_);

  // 8b. Exit handlers (registerExitHandler) and the main-module global-var
  // mirror used by RunExitHandlers. Without these roots, a GC cycle triggered
  // while an exit handler runs could sweep the registered functions
  // (CallableExt upvalues) or the mirrored module values.
  for (auto &h : exitHandlers_) {
    gc.TraceSlot(h);
  }
  for (auto &v : moduleVarsMirror_) {
    gc.TraceSlot(v);
  }

  // 8c. Sync-primitive and generator payloads reachable only from their
  // owning Object: channel buffers/waiters, mutex/WaitGroup/coScope waiters,
  // and the suspended HeapFrame of a generator object. The pre-parallel GC
  // relied on these coroutines being referenced elsewhere (e.g. a live
  // handle Slot in the creator's frame); the parallel runtime parks many
  // more coroutines at safepoints, so the collector traces the payloads
  // directly. Traced from the creation-time registry instead of a full-heap
  // walk - the walk made threshold-driven GC quadratic under churn (a
  // 30-second mark under ASan stalled the whole safepoint barrier).
  {
    std::lock_guard<std::mutex> lock(syncPayloadMutex_);
    for (auto *o : syncPayloadObjects_) {
      if (o == nullptr) {
        continue;
      }
      // Deliberately NOT taking each payload's primitive mutex: allocations
      // happen inside primitive critical sections (e.g. the select scan's
      // returnPair under the channel lock), and a single-worker inline
      // collection on the allocating thread - or a barrier collection on any
      // executor - acquiring the same mutex here self-deadlocks. Mutation
      // during the mark is excluded by the safepoint barrier: executor
      // threads park at slice boundaries and pool-thread members (the
      // CallFunctionAndReturn quorum guard) park at the nested dispatch
      // loop's cadence check, so no ALang execution is in flight while this
      // runs.
      if (o->chanData != nullptr) {
        for (auto &v : o->chanData->buffer) {
          gc.TraceSlot(v);
        }
        for (auto &w : o->chanData->sendWaiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
          gc.TraceSlot(w.value);
        }
        for (auto &w : o->chanData->recvWaiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
          gc.TraceSlot(w.value);
        }
      }
      if (o->waitData != nullptr) {
        for (auto *hf : o->waitData->waiters) {
          if (hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->mutexData != nullptr) {
        for (auto &w : o->mutexData->waiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
        }
      }
      if (o->scopeData != nullptr) {
        for (auto *hf : o->scopeData->children) {
          if (hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->generatorHf != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(o->generatorHf));
      }
    }
  }

  // 9. CallFunction auto-retainer objects (thread_local in module_api.cc)
  GcTraceCallResultRetainers(gc);
  // 9b. Native-held GC references (module api handouts): the refcount bumps
  // are invisible here, so the registry is the only thing keeping a
  // native-held object marked across the sweep.
  GcTraceNativeHeldRefs(gc);

  // Deferred marking: process the worklist until the reachable set is fully
  // marked. SweepPhase (in Collect) relies on complete marks.
  gc.DrainMarkStack();
}

// ==================== sweep-live island scan (forensic) ====================
//
// AL_SWEEPLIVE_SCAN=1: after a sweep collects its unmarked+rc>0 victims, this
// scan answers the question the SWEEPLIVE echo cannot: WHO still references
// each victim? It walks every live GC object's child surfaces (the same
// surfaces the mark walk uses) plus the VM's C++ slot holders (executor frame
// stacks - including fields GcMarkRoots does not trace - and the upvalue
// pool) and prints the holder chain. A chain ending at a MARKED object names
// the exact untraced field (the missing root edge); a chain ending with no
// GC-object holder means the holder lives in C++ memory outside the roots.
// Read-only and bounded: at most a few dozen full-heap passes per sweep.

namespace {

constexpr int kSweepLiveScanMaxHolders = 4;
constexpr int kSweepLiveScanMaxScans = 24;
constexpr int kSweepLiveScanMaxLevel = 5;

struct SweepLiveHit {
  GcHeader *holder;  // nullptr for non-GC C++ holders
  std::string edge;
};

const char *SweepLiveClassOf(GcHeader *obj) {
  switch (obj->type) {
    case GcType_Object:
      return reinterpret_cast<Object *>(obj)->className.c_str();
    case GcType_List:
      return "List";
    case GcType_Dict:
      return "Dict";
    case GcType_Set:
      return "Set";
    case GcType_String:
      return "String";
    case GcType_Bytes:
      return "Bytes";
    case GcType_HeapFrame:
      return "HeapFrame";
    case GcType_ExceptionInfo:
      return "ExceptionInfo";
    case GcType_Iterator:
      return "Iterator";
    default:
      return "?";
  }
}

// Walk one object's child surfaces exactly like MarkProcessOne and report the
// first direct reference to `victim`. Returns false when there is none.
bool SweepLiveScanChildren(GcHeader *holder, GcHeader *victim, std::string &edgeOut) {
  auto hit = [&](const Slot &s, const std::string &edge) -> bool {
    if (s.GcPtr() == victim) {
      edgeOut = edge;
      return true;
    }
    return false;
  };
  switch (holder->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(holder);
      size_t idx = 0;
      for (auto it = o->attrs.begin(); it != o->attrs.end(); ++it, ++idx) {
        if (hit(it.Value(), "attrs#" + std::to_string(idx))) {
          return true;
        }
      }
      for (size_t i = 0; i < o->flatAttrs.size(); ++i) {
        if (hit(o->flatAttrs[i], "flatAttrs[" + std::to_string(i) + "]")) {
          return true;
        }
      }
      if (o->listData != nullptr && reinterpret_cast<GcHeader *>(o->listData) == victim) {
        edgeOut = "listData";
        return true;
      }
      if (o->dictData != nullptr && reinterpret_cast<GcHeader *>(o->dictData) == victim) {
        edgeOut = "dictData";
        return true;
      }
      if (o->setData != nullptr && reinterpret_cast<GcHeader *>(o->setData) == victim) {
        edgeOut = "setData";
        return true;
      }
      break;
    }
    case GcType_List: {
      auto &elements = reinterpret_cast<List *>(holder)->elements;
      for (size_t i = 0; i < elements.size(); ++i) {
        if (hit(elements[i], "elem[" + std::to_string(i) + "]")) {
          return true;
        }
      }
      break;
    }
    case GcType_Dict: {
      size_t idx = 0;
      bool found = false;
      reinterpret_cast<Dict *>(holder)->entries.ForEach([&](const Slot &key, Slot &value) {
        if (found) {
          return;
        }
        if (key.GcPtr() == victim) {
          edgeOut = "entry[" + std::to_string(idx) + "].key";
          found = true;
        } else if (value.GcPtr() == victim) {
          edgeOut = "entry[" + std::to_string(idx) + "].value";
          found = true;
        }
        ++idx;
      });
      if (found) {
        return true;
      }
      break;
    }
    case GcType_Set: {
      auto &members = reinterpret_cast<Set *>(holder)->members;
      size_t idx = 0;
      for (const Slot &m : members) {
        if (hit(m, "member[" + std::to_string(idx) + "]")) {
          return true;
        }
        ++idx;
      }
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(holder);
      if (hit(hf->retainedClosure, "retainedClosure")) {
        return true;
      }
      if (hit(hf->result, "result")) {
        return true;
      }
      if (hit(hf->thrownValue, "thrownValue")) {
        return true;
      }
      for (size_t fi = 0; fi < hf->stack.size(); ++fi) {
        auto &f = hf->stack[fi];
        for (size_t i = 0; i < f.vars.size(); ++i) {
          if (hit(f.vars[i], "hf.vars[" + std::to_string(fi) + "][" + std::to_string(i) + "]")) {
            return true;
          }
        }
        for (size_t i = 0; i < f.slots.Size(); ++i) {
          if (hit(f.slots[i], "hf.slots[" + std::to_string(fi) + "][" + std::to_string(i) + "]")) {
            return true;
          }
        }
        if (f.names != nullptr) {
          for (auto &[nm, s] : *f.names) {
            if (hit(s, "hf.names[" + nm + "]")) {
              return true;
            }
          }
        }
        if (f.savedVars != nullptr) {
          for (size_t i = 0; i < f.savedVars->size(); ++i) {
            if (hit((*f.savedVars)[i], "hf.savedVars[" + std::to_string(fi) + "][" + std::to_string(i) + "]")) {
              return true;
            }
          }
        }
        if (f.moduleObject != nullptr && reinterpret_cast<GcHeader *>(f.moduleObject) == victim) {
          edgeOut = "hf.moduleObject[" + std::to_string(fi) + "]";
          return true;
        }
      }
      for (size_t wi = 0; wi < hf->resultWaiters.size(); ++wi) {
        if (reinterpret_cast<GcHeader *>(hf->resultWaiters[wi]) == victim) {
          edgeOut = "resultWaiters[" + std::to_string(wi) + "]";
          return true;
        }
      }
      Upvalue *uv = hf->openUpvalues;
      size_t ui = 0;
      while (uv != nullptr) {
        if (uv->isClosed && uv->heapValue.GcPtr() == victim) {
          edgeOut = "openUpvalue[" + std::to_string(ui) + "].heapValue";
          return true;
        }
        uv = uv->next;
        ++ui;
      }
      break;
    }
    case GcType_ExceptionInfo: {
      if (hit(reinterpret_cast<ExceptionInfo *>(holder)->payload, "payload")) {
        return true;
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(holder);
      if (it->container == victim) {
        edgeOut = "iterator.container";
        return true;
      }
      for (size_t i = 0; i < it->slots.size(); ++i) {
        if (hit(it->slots[i], "iterator.slots[" + std::to_string(i) + "]")) {
          return true;
        }
      }
      break;
    }
    default:
      break;
  }
  return false;
}

// Raw C++-side holder scans for one EXTERNAL verdict: slab pages (SlabAlloc
// containers), every readable mapping (thread stacks, module .data/.bss and
// the malloc heap - each hit is attributed to its mapping's pathname), and a
// census of coroutines parked with a native context (opaque C++ memory the
// roots cannot trace). Forensic builds only; the memory walk is bounded by
// an RSS growth guard so unpopulated anon pages cannot balloon RSS.
// Forensic scanner: walks slab pages and every readable mapping looking for
// raw pointer copies of a sweep-live victim - freed/poisoned memory is read
// DELIBERATELY, so the ASan shadow must not abort on the walk.
__attribute__((no_sanitize("address"))) void SweepLiveRawScan(GcHeader *victim) {
  const uint64_t needle = reinterpret_cast<uint64_t>(victim);
  auto rssPages = []() -> long {
    FILE *s = std::fopen("/proc/self/statm", "r");
    if (s == nullptr) {
      return -1;
    }
    long total = 0;
    long resid = 0;
    if (std::fscanf(s, "%ld %ld", &total, &resid) != 2) {
      resid = -1;
    }
    std::fclose(s);
    return resid;
  };
  const long rss0 = rssPages();

  // 1) Slab pages: a hit means a SlabAlloc-backed container (flat hash map
  //    buckets, SlabAlloc vectors) holds the victim.
  {
    uint64_t hits[16];
    const int found = GcCollector::instance().slab().SweepLiveRawScan(needle, hits, 8);
    std::fprintf(stderr, "[SWEEPLIVE-SCAN] slab scan: %d hit(s) for %p\n", found, (void *)victim);
    for (int i = 0; i < found && i < 8; ++i) {
      std::fprintf(stderr, "[SWEEPLIVE-SCAN]   slab hit page=%p byteOffset=%" PRIu64 "\n", (void *)hits[i * 2],
                   hits[i * 2 + 1]);
    }
  }

  // 2) Every readable mapping: thread stacks (C++ locals / native frames),
  //    named module regions (a module global holding the pointer) and the
  //    malloc heap (module contexts). ASan shadow bands are skipped by
  //    address range; the RSS guard aborts the walk if population of
  //    uncommitted pages exceeds the budget.
  {
    FILE *f = std::fopen("/proc/self/maps", "r");
    if (f == nullptr) {
      std::fprintf(stderr, "[SWEEPLIVE-SCAN] mem scan: cannot open /proc/self/maps\n");
    } else {
      char line[1024];
      const uint64_t kShadowLo = 0x7fff8000ULL;
      const uint64_t kShadowHi = 0x10007fff8000ULL;
      int regionsScanned = 0;
      int hitCount = 0;
      bool rssBail = false;
      while (!rssBail && std::fgets(line, sizeof(line), f) != nullptr) {
        uint64_t beg = 0;
        uint64_t end = 0;
        char perms[8] = {0};
        if (std::sscanf(line, "%" SCNx64 "-%" SCNx64 " %7s", &beg, &end, perms) != 3) {
          continue;
        }
        if (perms[0] != 'r' || end <= beg || end - beg < 65536) {
          continue;
        }
        if (beg >= kShadowLo && beg < kShadowHi) {
          continue;  // ASan shadow bands (low + high shadow)
        }
        // Pathname: the 7th field (start end perms offset dev inode path).
        const char *p = line;
        for (int field = 0; field < 6 && p != nullptr; ++field) {
          p = std::strchr(p, ' ');
          if (p != nullptr) {
            while (*p == ' ') {
              ++p;
            }
          }
        }
        char name[256] = "<anon>";
        bool named = false;
        if (p != nullptr && *p != '\0' && *p != '\n') {
          char pathBuf[240] = {0};
          const size_t len = std::strcspn(p, "\n");
          if (len < sizeof(pathBuf)) {
            std::memcpy(pathBuf, p, len);
            pathBuf[len] = '\0';
            std::snprintf(name, sizeof(name), "%s", pathBuf);
            named = true;
          }
        }
        // Skip named file-backed regions EXCEPT the main thread stack: file
        // mappings are code/rodata (read-only or shared), and writable module
        // .data/.bss still appear as NAMED rw regions - those we keep.
        const bool mainStack = std::strstr(name, "[stack]") != nullptr;
        if (named && !mainStack && perms[1] != 'w') {
          continue;
        }
        const uint64_t span = end - beg;
        const uint64_t cap = span > (512ULL << 20) ? (512ULL << 20) : span;
        for (uint64_t off = 0; off + sizeof(uint64_t) <= cap; off += 8) {
          if ((off & ((64ULL << 20) - 1)) == 0) {
            const long now = rssPages();
            if (now >= 0 && rss0 >= 0 && now - rss0 > 100000) {  // ~400MB
              rssBail = true;
              break;
            }
          }
          uint64_t v;
          std::memcpy(&v, reinterpret_cast<const char *>(beg) + off, sizeof(v));
          if (v == needle && hitCount < 8) {
            ++hitCount;
            std::fprintf(stderr,
                         "[SWEEPLIVE-SCAN]   mem hit at %p region=%s (%" PRIx64 "-%" PRIx64 " off=%" PRIu64 ")\n",
                         (void *)(beg + off), name, beg, end, off);
            // Context: 40 bytes around the hit, inside the region bounds.
            const uint64_t lo = (beg + off > beg + 32) ? beg + off - 32 : beg;
            const uint64_t hi = (beg + off + 40 <= end) ? beg + off + 40 : end;
            for (uint64_t a = lo & ~static_cast<uint64_t>(7); a + 8 <= hi; a += 8) {
              uint64_t w;
              std::memcpy(&w, reinterpret_cast<const void *>(a), sizeof(w));
              std::fprintf(stderr, "[SWEEPLIVE-SCAN]     %012" PRIx64 ": %016llx%s\n", a, (unsigned long long)w,
                           a == beg + off ? "  <== victim ptr" : "");
            }
          }
        }
        if (!rssBail) {
          ++regionsScanned;
        }
      }
      std::fclose(f);
      std::fprintf(stderr, "[SWEEPLIVE-SCAN] mem scan done: %d region(s), %d hit(s), rssBail=%d\n", regionsScanned,
                   hitCount, rssBail ? 1 : 0);
    }
  }

  // 3) Census: coroutines parked with a native context. The ctx is opaque
  //    C++ memory; its payload is a prime EXTERNAL candidate.
  int ctxCoros = 0;
  GcCollector::instance().ForEachHeapObject([&](GcHeader *h) {
    if (h->type != GcType_HeapFrame) {
      return;
    }
    auto *hf = reinterpret_cast<HeapFrame *>(h);
    if (hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
      std::fprintf(stderr, "[SWEEPLIVE-SCAN] native-ctx coro=%llu state=%d ctx=%p retryPc=%zu\n",
                   (unsigned long long)hf->logCoroId, static_cast<int>(hf->state),
                   hf->coroNativeContext.load(std::memory_order_relaxed), hf->retryPc);
      ++ctxCoros;
    }
  });
  std::fprintf(stderr, "[SWEEPLIVE-SCAN] native-ctx coros: %d\n", ctxCoros);
}

}  // namespace

void VM::SweepLiveScanIsland(GcHeader *victim) {
  // Raw C++-memory passes run once per sweep, for the first EXTERNAL verdict
  // at any level (the outmost GC-visible node of a C++-rooted island is the
  // one whose holder region the maps scan attributes). Later victims add no
  // attribution value.
  const bool allowRawScan = sweepLiveLogged_ == 1;
  bool rawScanDone = false;
  struct Node {
    GcHeader *obj;
    int level;
    std::string path;
  };
  std::vector<Node> frontier;
  frontier.push_back({victim, 0, "victim"});
  std::vector<GcHeader *> visited;
  visited.push_back(victim);
  int scans = 0;

  // Executor frame stacks: the same surfaces GcMarkRoots traces PLUS fields
  // it does not (retainedCallable) - a hit there names the missing trace.
  auto scanExecFrames = [&](std::vector<Frame> &stack, const std::string &label) {
    for (size_t fi = 0; fi < stack.size(); ++fi) {
      auto &f = stack[fi];
      auto check = [&](const Slot &s, const std::string &edge) {
        if (s.GcPtr() == victim) {
          std::fprintf(stderr, "[SWEEPLIVE-SCAN] C++ HOLDER %s frame=%zu edge=%s\n", label.c_str(), fi, edge.c_str());
        }
      };
      for (size_t i = 0; i < f.vars.size(); ++i) {
        check(f.vars[i], "vars[" + std::to_string(i) + "]");
      }
      for (size_t i = 0; i < f.slots.Size(); ++i) {
        check(f.slots[i], "slots[" + std::to_string(i) + "]");
      }
      if (f.retainedCallable.GcPtr() == victim) {
        std::fprintf(stderr,
                     "[SWEEPLIVE-SCAN] C++ HOLDER %s frame=%zu edge=retainedCallable (NOT traced by GcMarkRoots)\n",
                     label.c_str(), fi);
      }
    }
  };

  // Class-init var snapshots: owning refs held by Code::cachedClassInitVars
  // (untraced by GcMarkRoots before the 2a fix - a hit here names the
  // snapshot as the holder for the mark-invisible family).
  for (auto &cd : codes_) {
    const auto *snapVars = static_cast<const std::vector<Slot> *>(cd.cachedClassInitVars);
    if (snapVars == nullptr) {
      continue;
    }
    for (size_t si = 0; si < snapVars->size(); ++si) {
      if ((*snapVars)[si].GcPtr() == victim) {
        std::fprintf(stderr, "[SWEEPLIVE-SCAN] C++ HOLDER code=%s edge=cachedClassInitVars[%zu]\n", cd.name.c_str(),
                     si);
      }
    }
  }

  scanExecFrames(execDefault_.frameStack_, "execDefault");
  if (execDefault_.coroSavedStack_ != nullptr) {
    scanExecFrames(*execDefault_.coroSavedStack_, "execDefault.saved");
  }
  for (auto *we : RegisteredExecs()) {
    scanExecFrames(we->frameStack_, "workerExec");
    if (we->coroSavedStack_ != nullptr) {
      scanExecFrames(*we->coroSavedStack_, "workerExec.saved");
    }
  }
  {
    std::lock_guard<std::mutex> poolLock(poolExecMutex_);
    for (auto *pe : poolExecs_) {
      scanExecFrames(pe->frameStack_, "poolExec");
      if (pe->coroSavedStack_ != nullptr) {
        scanExecFrames(*pe->coroSavedStack_, "poolExec.saved");
      }
    }
  }
  // Upvalue pool: cells and closed upvalues hold captured slots.
  upvaluePool_.ForEachUpvalue([&](Upvalue *uv) {
    if (uv->heapValue.GcPtr() == victim) {
      std::fprintf(stderr, "[SWEEPLIVE-SCAN] C++ HOLDER upvalue=%p closed=%d rc=%d edge=heapValue\n", (void *)uv,
                   uv->isClosed ? 1 : 0, uv->refcount.load(std::memory_order_relaxed));
    }
  });

  while (!frontier.empty() && scans < kSweepLiveScanMaxScans) {
    Node node = frontier.back();
    frontier.pop_back();
    std::vector<SweepLiveHit> hits;
    GcCollector::instance().ForEachHeapObject([&](GcHeader *obj) {
      if (obj == node.obj) {
        return;  // a self-referencing victim is its own holder - skip
      }
      if (static_cast<int>(hits.size()) >= kSweepLiveScanMaxHolders) {
        return;
      }
      std::string edge;
      if (SweepLiveScanChildren(obj, node.obj, edge)) {
        hits.push_back({obj, edge});
      }
    });
    ++scans;
    if (hits.empty()) {
      std::fprintf(stderr,
                   "[SWEEPLIVE-SCAN] level=%d node=%p (%s, path=%s) EXTERNAL: no GC-object holder - the "
                   "reference lives in C++ memory outside every traced surface\n",
                   node.level, (void *)node.obj, SweepLiveClassOf(node.obj), node.path.c_str());
      if (allowRawScan && !rawScanDone) {
        rawScanDone = true;
        SweepLiveRawScan(node.obj);
      }
      continue;
    }
    for (auto &h : hits) {
      std::fprintf(stderr,
                   "[SWEEPLIVE-SCAN] level=%d node=%p(%s) <- holder=%p type=%d cls=%s rc=%llu marked=%d "
                   "path=%s edge=%s\n",
                   node.level, (void *)node.obj, SweepLiveClassOf(node.obj), (void *)h.holder,
                   static_cast<int>(h.holder->type), SweepLiveClassOf(h.holder),
                   (unsigned long long)h.holder->refcount.load(std::memory_order_relaxed), h.holder->marked ? 1 : 0,
                   node.path.c_str(), h.edge.c_str());
      if (h.holder->marked) {
        std::fprintf(stderr,
                     "[SWEEPLIVE-SCAN]   ROOT-EDGE: marked holder reaches the island via %s - the mark walk "
                     "misses this field\n",
                     h.edge.c_str());
        continue;
      }
      bool seen = false;
      for (auto *v : visited) {
        if (v == h.holder) {
          seen = true;
          break;
        }
      }
      if (!seen && node.level < kSweepLiveScanMaxLevel) {
        visited.push_back(h.holder);
        frontier.push_back({h.holder, node.level + 1, h.edge});
      }
    }
  }
  if (scans >= kSweepLiveScanMaxScans) {
    std::fprintf(stderr, "[SWEEPLIVE-SCAN] scan budget exhausted (%d full-heap passes); island walk truncated\n",
                 scans);
  }
}

VM::SweepVerdict VM::SweepIslandVerdict(GcHeader *victim) {
  // Quiet collection verdict for a grace-expired victim (unmarked, rc > 0).
  // Same holder walk as the forensic scan, three exits:
  //   - a MARKED holder (the mark walk missed that field) or a holder-less
  //     node (the reference lives in C++ memory the roots cannot see) keeps
  //     the island alive;
  //   - a holder fan-in wider than the cap, an island deeper than the walk,
  //     or an exhausted per-sweep scan budget keeps the island alive
  //     (unattributable = not proven dead);
  //   - an island that closes entirely under unmarked GC holders is a true
  //     RC cycle: collectable.
  // The sweep runs at the safepoint barrier with marks intact, so holder
  // mark states are the round's real states. A kept object stays heap-linked
  // and rc-managed; the rc path frees it the round its real holder releases
  // it (including the round a swept parent's child-pin release drops it).
  // Every ambiguous exit keeps the object - a leak is recoverable, a
  // premature free under a live holder is not.
  constexpr int kVerdictMaxScans = 16;
  constexpr int kVerdictMaxLevel = 5;
  constexpr size_t kVerdictMaxHolders = 32;
  auto &gc = GcCollector::instance();
  struct Node {
    GcHeader *obj;
    int level;
  };
  std::vector<Node> frontier;
  frontier.push_back({victim, 0});
  std::vector<GcHeader *> visited;
  visited.push_back(victim);
  int scans = 0;
  while (!frontier.empty()) {
    if (gc.verdictScanBudget_ <= 0 || scans >= kVerdictMaxScans) {
      return SweepVerdict::KeepAlive;
    }
    --gc.verdictScanBudget_;
    ++scans;
    Node node = frontier.back();
    frontier.pop_back();
    std::vector<GcHeader *> holders;
    bool holderOverflow = false;
    GcCollector::instance().ForEachHeapObject([&](GcHeader *obj) {
      if (obj == node.obj || holderOverflow) {
        return;
      }
      std::string edge;
      if (SweepLiveScanChildren(obj, node.obj, edge)) {
        if (holders.size() >= kVerdictMaxHolders) {
          holderOverflow = true;
          return;
        }
        holders.push_back(obj);
      }
    });
    if (holderOverflow || holders.empty()) {
      return SweepVerdict::KeepAlive;
    }
    for (auto *h : holders) {
      if (h->marked) {
        return SweepVerdict::KeepAlive;
      }
      bool seen = false;
      for (auto *v : visited) {
        if (v == h) {
          seen = true;
          break;
        }
      }
      if (!seen) {
        if (node.level >= kVerdictMaxLevel) {
          return SweepVerdict::KeepAlive;
        }
        visited.push_back(h);
        frontier.push_back({h, node.level + 1});
      }
    }
  }
  return SweepVerdict::CycleCollectable;
}

size_t VM::GetFreeVarCount(ssize_t codeIndex) const {
  if (codeIndex < 0 || static_cast<size_t>(codeIndex) >= codes_.size()) {
    return 0;
  }
  return codes_[static_cast<size_t>(codeIndex)].freeVarNames.size();
}

// Load the constants by index from const pool.

}  // namespace vm
}  // namespace lang
