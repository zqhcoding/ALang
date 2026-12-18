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

// gc_diag.cc - the diagnostic round body (the gc module's read-only surface).
//
//   - Runs at the safepoint barrier inside the sweeping gate (BeginSweep..
//     EndSweep): every mutator is parked, the heap list is quiesced, native
//     frees are deferred - the same observation window the collectors use.
//   - READ-ONLY: nothing is reclaimed. gc.audit / gc.snapshot / gc.diff walk
//     the heap; gc.findCycles reuses the trial-deletion verdict with
//     reclamation redirected into a record (diagIslands_); gc.retainers /
//     gc.auditObject run a reverse-holder walk.
//   - The report travels back through the collector's diagResult_ slot; the
//     requesting thread reads it after its statement-level arrival (the
//     explicit-collect cadence hook).

#include "vm/vm.h"
#include "vm/gc_children.h"
#include "vm/gc_root_walk.h"

#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace lang {
namespace vm {

namespace {

// Steady-clock ms (the roundStart the trial-deletion breadcrumbs want).
int64_t DiagNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

std::string TypeNameOf(int type) {
  switch (type) {
    case GcType_Object:
      return "object";
    case GcType_List:
      return "list";
    case GcType_Dict:
      return "dict";
    case GcType_Set:
      return "set";
    case GcType_String:
      return "string";
    case GcType_Bytes:
      return "bytes";
    case GcType_HeapFrame:
      return "heapFrame";
    case GcType_ExceptionInfo:
      return "exceptionInfo";
    case GcType_Iterator:
      return "iterator";
    default:
      return "other";
  }
}

// The (type, class) identity of one heap object - the histogram bucket key.
void ClassifyBucket(std::vector<GcDiagTypeCount> &hist, GcHeader *h) {
  const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
  for (auto &tc : hist) {
    if (tc.type == static_cast<int>(h->type) && tc.className == cls) {
      tc.count += 1;
      return;
    }
  }
  hist.push_back(GcDiagTypeCount{static_cast<int>(h->type), cls, 1});
}

std::string HeapDetailOf(GcHeader *h) {
  const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
  std::string name = cls[0] != '\0' ? cls : TypeNameOf(h->type);
  char buf[24];
  std::snprintf(buf, sizeof(buf), "@%p", static_cast<void *>(h));
  return name + buf;
}

// Frame-level attribution for a heap-frame holder: lifecycle state, coroutine
// id, stack depth, and the exact storage (frame index + slot kind + key or
// index) that references the target. A bare address cannot tell the module
// frame from a parked coroutine root. Mirrors the heap-frame visit surface of
// the child walk (closure slot, result slots, result pin, operand stack, vars,
// names, saved vars, callables, capture cells) so nothing the walk traverses
// is missing from the report. Reachability-only edges (resultWaiters,
// moduleObject back-pointer) are deliberately not holders and stay out.
std::string HeapFrameHolderDetail(GcHeader *h, GcHeader *target) {
  auto *hf = reinterpret_cast<HeapFrame *>(h);
  // Dump the module frame's operand stack contents (types only) whenever the
  // target is found on a frame's operand stack: a stale entry is only
  // identifiable when the whole stack shape is visible (which statement left
  // it, whether the stack is balanced).
  bool hitNeedsStackDump = false;
  for (size_t fi = 0; fi < hf->stack.size() && !hitNeedsStackDump; ++fi) {
    const Frame &f = hf->stack[fi];
    for (size_t si = 0; si < f.slots.Size(); ++si) {
      if (f.slots[si].GcPtr() == target) {
        hitNeedsStackDump = true;
      }
    }
  }
  std::string detail = " id=" + std::to_string(hf->logCoroId) + " state=" + std::string(CoroStateStr(hf->state));
  size_t depth = hf->stackDepth;
  if (depth > hf->stack.size()) {
    depth = hf->stack.size();
  }
  detail += " frames=" + std::to_string(depth);
  std::string where;
  auto note = [&where](std::string w) {
    if (where.empty()) {
      where = std::move(w);
    }
  };
  auto isTarget = [target](const Slot &s) { return s.GcPtr() == target; };
  if (isTarget(hf->retainedClosure)) {
    note("retainedClosure");
  }
  if (isTarget(hf->result)) {
    note("result");
  }
  if (isTarget(hf->thrownValue)) {
    note("thrownValue");
  }
  if (isTarget(hf->rawExceptionValue)) {
    note("rawExceptionValue");
  }
  if (hf->resultPinFor == target) {
    note("resultPinFor");
  }
  Upvalue *ou = hf->openUpvalues;
  while (ou != nullptr) {
    if (ou->closeState.load(std::memory_order_acquire) == kUvClosed && ou->heapValue.GcPtr() == target) {
      note("openUpvalues");
    }
    ou = ou->next;
  }
  for (size_t fi = 0; fi < hf->stack.size(); ++fi) {
    const Frame &f = hf->stack[fi];
    const std::string fr = "frame[" + std::to_string(fi) + "]";
    for (size_t si = 0; si < f.slots.Size(); ++si) {
      if (isTarget(f.slots[si])) {
        note(fr + ".stack[" + std::to_string(si) + "]");
      }
    }
    if (hitNeedsStackDump && fi == 0) {
      detail += " stackSize=" + std::to_string(f.slots.Size());
      for (size_t si = 0; si < f.slots.Size(); ++si) {
        detail += " [" + std::to_string(si) + "]=" + GetSlotTypeStr(f.slots[si]);
      }
    }
    for (size_t vi = 0; vi < f.vars.size(); ++vi) {
      if (isTarget(f.vars[vi])) {
        note(fr + ".vars[" + std::to_string(vi) + "]");
      }
    }
    if (f.names != nullptr) {
      for (const auto &[n, s] : *f.names) {
        if (isTarget(s)) {
          note(fr + ".names[" + n + "]");
        }
      }
    }
    if (f.savedVars != nullptr) {
      for (size_t si = 0; si < f.savedVars->size(); ++si) {
        if (isTarget((*f.savedVars)[si])) {
          note(fr + ".savedVars[" + std::to_string(si) + "]");
        }
      }
    }
    if (isTarget(f.retainedCallable)) {
      note(fr + ".retainedCallable");
    }
    if (isTarget(f.traceLocalHook)) {
      note(fr + ".traceLocalHook");
    }
    if (f.captureCells != nullptr) {
      for (const auto &[cellId, uv] : f.captureCells->cells) {
        if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed &&
            uv->heapValue.GcPtr() == target) {
          note(fr + ".captureCell[" + std::to_string(cellId) + "]");
        }
      }
    }
  }
  if (!where.empty()) {
    detail += " holds " + where;
  }
  return detail;
}

// One root-structure holder hit (the generic root walk carries no per-frame
// context; the category is the detail - the frame-level attribution lives in
// the forensic echo, ScanExecFramesForPtr).
void RecordRootHolder(std::vector<GcDiagHolder> &holders) {
  for (auto &hd : holders) {
    if (hd.kind == "root") {
      return;
    }
  }
  holders.push_back(GcDiagHolder{"root",
                                 "a root structure names the target (frame stack / scheduler queue / "
                                 "module cache / temp root)"});
}

void RecordHeapHolder(std::vector<GcDiagHolder> &holders, GcHeader *h, const std::string &attribution = "") {
  std::string detail = HeapDetailOf(h) + attribution;
  // Container holders carry their element count: a list holder's length
  // tells a leaking batch's bookkeeping list (thousands of members) apart
  // from a user container at a glance.
  if (h->type == GcType_Object) {
    auto *o = reinterpret_cast<Object *>(h);
    if (o->listData != nullptr) {
      detail += " len=" + std::to_string(o->listData->Len());
    }
  } else if (h->type == GcType_List) {
    auto *l = reinterpret_cast<List *>(h);
    detail += " len=" + std::to_string(l->elements.size());
  }
  for (auto &hd : holders) {
    if (hd.kind == "heap" && hd.detail == detail) {
      return;
    }
  }
  holders.push_back(GcDiagHolder{"heap", detail});
}

void RecordUpvalueHolder(std::vector<GcDiagHolder> &holders, GcHeader *h) {
  const std::string detail = HeapDetailOf(h) + " (via closure upvalue)";
  for (auto &hd : holders) {
    if (hd.kind == "upvalue" && hd.detail == detail) {
      return;
    }
  }
  holders.push_back(GcDiagHolder{"upvalue", detail});
}

// Root-structure match walk (retainers/auditObject): names the target when a
// root structure holds it directly. Reuses the shared root enumeration - no
// duplicated structure list.
struct RootMatchSink {
  using RootSlot = lang::vm::Slot;
  GcHeader *target;
  bool *named;
  int64_t *edges;
  void Slot(const RootSlot &s) {
    if (s.GcPtr() == target) {
      *named = true;
      *edges += 1;
    }
  }
  void Header(GcHeader *h) {
    if (h == target) {
      *named = true;
      *edges += 1;
    }
  }
  void Upvalue(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Cell(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Callable(CallableExt *ext) {
    if (ext == nullptr || ext->upvalues == nullptr) {
      return;
    }
    for (int i = 0; i < ext->upvalueCount; ++i) {
      struct Upvalue *uv = ext->upvalues[i];
      if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
        Slot(uv->heapValue);
      }
    }
  }
};

// The root-named set (the audit's sanity surface: every unmarked report entry
// is BY CONSTRUCTION not root-named - the mark pass already consumed them).
struct RootNameSink {
  using RootSlot = lang::vm::Slot;
  std::unordered_set<GcHeader *> *roots;
  void Slot(const RootSlot &s) {
    if (s.GcPtr() != nullptr) {
      roots->insert(s.GcPtr());
    }
  }
  void Header(GcHeader *h) {
    if (h != nullptr) {
      roots->insert(h);
    }
  }
  void Upvalue(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Cell(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Callable(CallableExt *ext) {
    if (ext == nullptr || ext->upvalues == nullptr) {
      return;
    }
    for (int i = 0; i < ext->upvalueCount; ++i) {
      struct Upvalue *uv = ext->upvalues[i];
      if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
        Slot(uv->heapValue);
      }
    }
  }
};

}  // namespace

bool GcCollector::RequestDiag(GcDiagOp op, GcHeader *target, uint64_t arg, std::string *err) {
  std::lock_guard<std::mutex> lock(diagMutex_);
  if (diagRequested_ || diagInFlight_) {
    if (err != nullptr) {
      *err = "a diagnostic round is already pending or its report unread";
    }
    return false;
  }
  diagOp_ = op;
  diagTarget_ = target;
  diagArg_ = arg;
  diagResult_ = GcDiagResult{};
  diagResult_.op = op;
  diagRequested_ = true;
  return true;
}

GcDiagResult GcCollector::TakeDiagResult() {
  std::lock_guard<std::mutex> lock(diagMutex_);
  if (!diagInFlight_) {
    // No report yet: the staged request stays untouched - its round still
    // runs (the cadence hook or a re-armed barrier drives it) and gc.result()
    // takes the report then.
    return GcDiagResult{};
  }
  GcDiagResult r = std::move(diagResult_);
  diagResult_ = GcDiagResult{};
  diagInFlight_ = false;
  return r;
}

bool GcCollector::DiagStaged() {
  std::lock_guard<std::mutex> lock(diagMutex_);
  return diagRequested_ && !diagInFlight_;
}

bool GcCollector::DiagReportReady() {
  std::lock_guard<std::mutex> lock(diagMutex_);
  return diagInFlight_;
}

namespace {

const char *RcAuditTypeName(int type) {
  switch (type) {
    case GcType_Object:
      return "Object";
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
      return "Other";
  }
}

// Reverse-holder naming for an unaccounted object (the audit's calibration
// surface): heap reverse edges, a root-slot match, and the collector's C++
// registries. Bounded output; the mirrors of the canary's holder walk.
struct RcAuditRootMatchSink {
  GcHeader *target;
  bool matched = false;
  void Slot(const Slot &s) {
    const SlotType st = s.Type();
    if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
      return;
    }
    if (s.GcPtr() == target) {
      matched = true;
    }
  }
  void Header(GcHeader *h) {
    if (h == target) {
      matched = true;
    }
  }
  void Upvalue(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Cell(struct Upvalue *uv) { Slot(uv->heapValue); }
  void Callable(CallableExt *ext) {
    if (ext == nullptr || ext->upvalues == nullptr) {
      return;
    }
    for (int i = 0; i < ext->upvalueCount; ++i) {
      struct Upvalue *uv = ext->upvalues[i];
      if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
        Slot(uv->heapValue);
      }
    }
  }
};

constexpr size_t kRcAuditHolderLines = 4;

// Region markers for the diagnostic round: the atomic loads inside the walks
// are opaque to ASan (a raw SIGSEGV skips the sanitizer report), so a
// regional stderr trail is the fastest post-mortem attribution tool. Gated
// behind AL_DIAG_TRACE to keep normal runs silent.
static bool DiagTraceOn() {
  static const bool on = std::getenv("AL_DIAG_TRACE") != nullptr;
  return on;
}
#define DIAG_TRACE(region)                                 \
  do {                                                     \
    if (DiagTraceOn()) {                                   \
      std::fprintf(stderr, "[DIAG-TRACE] %s\n", (region)); \
      std::fflush(stderr);                                 \
    }                                                      \
  } while (0)

void NameUnaccountedHolders(VM *vm, GcHeader *target, std::vector<std::string> &out) {
  size_t named = 0;
  GcCollector::instance().ForEachHeapObject([&](GcHeader *h) {
    if (h == target || named >= kRcAuditHolderLines) {
      return;
    }
    const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
    const std::string holderName =
      std::string(RcAuditTypeName(static_cast<int>(h->type))) + (cls[0] == '\0' ? "" : std::string("/") + cls);
    ForEachGcChild(
      vm, h,
      [&](const Slot &s) {
        if (named >= kRcAuditHolderLines) {
          return;
        }
        const SlotType st = s.Type();
        if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
          CallableExt *ext = s.GetCallable();
          if (ext == nullptr || ext->upvalues == nullptr) {
            return;
          }
          for (int i = 0; i < ext->upvalueCount; ++i) {
            struct Upvalue *uv = ext->upvalues[i];
            if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed &&
                uv->heapValue.GcPtr() == target) {
              out.push_back("upvalue of " + holderName);
              named += 1;
              return;
            }
          }
          return;
        }
        if (s.GcPtr() == target) {
          out.push_back("slot of " + holderName);
          named += 1;
        }
      },
      [&](GcHeader *ch, bool refHeld) {
        if (refHeld && ch == target && named < kRcAuditHolderLines) {
          out.push_back("data edge from " + holderName);
          named += 1;
        }
      });
  });
  if (vm != nullptr && named < kRcAuditHolderLines) {
    RcAuditRootMatchSink sink{target};
    vm->ForEachRootSlot(sink);
    if (sink.matched) {
      out.push_back("root slot (mark roots)");
      named += 1;
    }
  }
  auto &gc = GcCollector::instance();
  for (GcHeader *h : gc.SnapshotTempRoots()) {
    if (h == target && named < kRcAuditHolderLines) {
      out.push_back("temp-root registry");
      named += 1;
    }
  }
  for (GcHeader *h : GcCollector::t_deferredTempRoots) {
    if (h == target && named < kRcAuditHolderLines) {
      out.push_back("deferred temp roots (this thread)");
      named += 1;
    }
  }
}

}  // namespace

namespace {
// A freed-but-still-linked heap node hit by a diagnostic walk: count it as
// bookkeeping damage (the corrupt surface) instead of faulting on the
// free-path poison. The raw address goes to stderr for correlation with the
// slab free ring; the header itself is unreadable, so the sample carries no
// type or class name.
void RecordFreedLinkedSample(GcDiagResult &out, GcHeader *h) {
  out.rcCorrupt += 1;
  GcDiagResult::RcAuditSample sample;
  sample.type = -1;
  sample.rc = 0;
  sample.expected = 0;
  sample.flags = 0;
  if (out.rcCorruptSamples.size() < 8) {
    out.rcCorruptSamples.push_back(std::move(sample));
  }
  std::fprintf(stderr, "[RC-AUDIT] freed-but-linked node %p hit during the heap walk\n", (void *)h);
}
}  // namespace

void GcCollector::DiagRound() {
  GcDiagOp op = GcDiagOp::kAudit;
  GcHeader *target = nullptr;
  uint64_t arg = 0;
  {
    std::lock_guard<std::mutex> lock(diagMutex_);
    op = diagOp_;
    target = diagTarget_;
    arg = diagArg_;
    // Consume the request completely: leaving the op behind would let a
    // re-armed barrier re-run the round against a cleared target (the
    // retainers/auditObject walk dereferences it).
    diagOp_ = GcDiagOp::kNone;
    diagTarget_ = nullptr;
    diagRequested_ = false;
  }

  GcDiagResult &out = diagResult_;
  out.op = op;
  // kRcAudit's expected-unit ledger (per-object unit counts); built by the
  // kRcAudit case below.
  std::unordered_map<GcHeader *, int64_t> expected;

  // Root census (shared by every op): GcMarkRoots clears the birth-guard
  // marks, traces every C++ root structure (the interned pool included) and
  // drains the deferred mark stack. The marks are round-local scratch - the
  // next mark round clears them first thing.
  if (vm_ != nullptr) {
    vm_->GcMarkRoots();
  }

  switch (op) {
    case GcDiagOp::kNone:
      break;
    case GcDiagOp::kRcAudit: {
      DIAG_TRACE("kRcAudit-enter");
      // Universal rc bookkeeping audit: every non-interned, non-namespace
      // heap object's rc minus its enumerable strong units. Design intent
      // is NOT completeness - an unaccounted unit (rc > expected) is a
      // SIGNAL naming a non-enumerable C++ holder (the dangling-unit
      // family); rc < expected names bookkeeping damage. rc <= 0 objects
      // skip (a destroy claim in flight owns their edges).
      // 1. Root slots (temp roots, frame stacks, scheduler queues, exec
      //    states, module caches, closed upvalues, sync payloads, the
      //    native-held + call-result registries): one unit each.
      LedgerUnitSink rootSink{expected};
      if (vm_ != nullptr) {
        vm_->ForEachRootSlot(rootSink);
        // The walk double-enumerates the coordinator exec's surfaces;
        // subtract one copy so each unit counts once.
        std::unordered_map<GcHeader *, int64_t> dup;
        vm_->CountCoordinatorExecUnits(dup);
        for (auto &kv : dup) {
          expected[kv.first] -= kv.second;
        }
      }
      // 2b. Weak-container wrapper maps: WeakContainerData::wrapperFor owns
      //     one unit per key-side wrapper (the ownership fix that keeps the
      //     prune's dead-check dereference safe) - a C++ registry the child
      //     walk cannot see, counted here like the other registries.
      ForEachHeapObject([&](GcHeader *h) {
        if (h->type == GcType_Object) {
          Object *o = reinterpret_cast<Object *>(h);
          if (o->weakContainerData != nullptr) {
            for (auto &kv : o->weakContainerData->wrapperFor) {
              if (kv.second != nullptr) {
                rootSink.Bump(reinterpret_cast<GcHeader *>(kv.second));
              }
            }
          }
        }
      });
      // 2. Whole-heap child edges: strong slot edges and refHeld header
      //    edges carry units. Namespace/interned objects' outgoing slots
      //    still count into their (auditable) targets; the attrs/flatAttrs
      //    duplicated slot pair holds two real units and counts twice -
      //    consistent with the canary's edge accounting.
      ForEachHeapObject([&](GcHeader *h) {
        // A freed-but-still-linked node carries the free-path poison over
        // its payload fields - the audit exists to REPORT that corruption,
        // not to fault on it. Probe before touching the payload and record
        // a corrupt sample; the raw address goes to stderr for correlation
        // with the free ring.
        if (memdbg::MemDebugOn() &&
            GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
          RecordFreedLinkedSample(out, h);
          return;
        }
        ForEachGcChild(
          vm_, h,
          [&](const Slot &s) {
            const SlotType st = s.Type();
            if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
              return;  // upvalue units ride the upvalue-pool root walk
            }
            rootSink.Bump(s.GcPtr());
          },
          [&](GcHeader *ch, bool refHeld) {
            if (refHeld) {
              rootSink.Bump(ch);
            }
          });
      });
      DIAG_TRACE("kRcAudit-newborn");
      // 3. Collector-owned pins: newborn birth pins, queued candidate pins,
      //    pending data-child pins (temp roots ride the root walk).
      {
        std::lock_guard<std::mutex> lock(newbornMutex_);
        for (const auto &rec : newbornPendingList_) {
          // The list entry lags arbitrarily behind the birth (it is the
          // prune's classification bookkeeping); the kBirthPinFlag owns the
          // exactly-once release, so only the flag names a live unit. An
          // entry may name an object the rc path freed before the drain
          // (the pin-ledger skew this audit exists to surface) - the
          // free-path poison guards the flag read.
          if (rec.h == nullptr) {
            continue;
          }
          if (memdbg::MemDebugOn() && GcCollector::instance().slab().AsanProbeRangePublic(
                                        reinterpret_cast<char *>(rec.h) + 8, sizeof(uint64_t))) {
            RecordFreedLinkedSample(out, rec.h);
            continue;
          }
          if ((rec.h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) != 0) {
            rootSink.Bump(rec.h);
          }
        }
      }
      DIAG_TRACE("kRcAudit-candidate");
      {
        std::lock_guard<std::mutex> lock(candidateMutex_);
        for (const auto &entry : candidateDeque_) {
          // Same arbitration: an eagerly claimed pin cleared kCandidateFlag
          // (its unit was consumed by the claimer) - only the flag counts.
          // Same freed-before-drain poison guard as the newborn list above.
          if (entry.h == nullptr || !entry.pinned) {
            continue;
          }
          if (memdbg::MemDebugOn() && GcCollector::instance().slab().AsanProbeRangePublic(
                                        reinterpret_cast<char *>(entry.h) + 8, sizeof(uint64_t))) {
            RecordFreedLinkedSample(out, entry.h);
            continue;
          }
          if ((entry.h->sweepGrace.load(std::memory_order_relaxed) & kCandidateFlag) != 0) {
            rootSink.Bump(entry.h);
          }
        }
      }
      DIAG_TRACE("kRcAudit-dataRelease");
      {
        std::lock_guard<std::mutex> lock(dataReleaseMutex_);
        for (GcHeader *h : pendingDataReleases_) {
          if (h == nullptr) {
            continue;
          }
          if (memdbg::MemDebugOn() &&
              GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
            RecordFreedLinkedSample(out, h);
            continue;
          }
          rootSink.Bump(h);
        }
      }
      // Instruction-scoped deferred temp roots of the ROUND thread (the
      // coordinator): each entry holds a real GcRef unit until the next
      // instruction boundary drains it. Other threads' batches drain at
      // their own safepoint arrival before parking; a residue here would
      // surface as an unaccounted unit on their objects.
      for (GcHeader *h : t_deferredTempRoots) {
        rootSink.Bump(h);
      }
      for (const auto &kv : expected) {
        out.rcEdges += static_cast<uint64_t>(kv.second > 0 ? kv.second : 0);
      }
      DIAG_TRACE("kRcAudit-diff");
      // 4. The diff.
      ForEachHeapObject([&](GcHeader *h) {
        if (memdbg::MemDebugOn() &&
            GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
          RecordFreedLinkedSample(out, h);
          return;
        }
        if (IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
          return;
        }
        const int64_t rc = static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
        if (rc <= 0) {
          return;
        }
        DIAG_TRACE("kRcAudit-sample");
        out.rcAudited += 1;
        const auto it = expected.find(h);
        const int64_t exp = it == expected.end() ? 0 : it->second;
        if (rc > exp) {
          out.rcUnaccounted += 1;
          ClassifyBucket(out.histogram, h);
          if (out.rcUnaccountedSamples.size() < 8) {
            GcDiagResult::RcAuditSample sample;
            sample.type = static_cast<int>(h->type);
            sample.className = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className : "";
            sample.rc = rc;
            sample.expected = exp;
            sample.flags = h->sweepGrace.load(std::memory_order_relaxed);
            NameUnaccountedHolders(vm_, h, sample.holders);
            out.rcUnaccountedSamples.push_back(std::move(sample));
          }
        } else if (rc < exp) {
          out.rcCorrupt += 1;
          ClassifyBucket(out.rcCorruptHist, h);
          if (out.rcCorruptSamples.size() < 8) {
            GcDiagResult::RcAuditSample sample;
            sample.type = static_cast<int>(h->type);
            sample.className = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className : "";
            sample.rc = rc;
            sample.expected = exp;
            sample.flags = h->sweepGrace.load(std::memory_order_relaxed);
            NameUnaccountedHolders(vm_, h, sample.holders);
            out.rcCorruptSamples.push_back(std::move(sample));
          }
        }
      });
      // Accounted-sample holder naming (AL_RC_AUDIT_ACCT=<bucket-name>): the
      // ledger-clean face the strand investigations need. An object whose
      // units all sit on enumerable surfaces passes the diff silently, so a
      // bounded retention (whole containers held until exit by some root
      // surface) is invisible to the unaccounted report. When the env names
      // a bucket, the first few audited objects of that bucket with the
      // requested rc get the same holder walk the unaccounted samples get,
      // printed straight to stderr.
      {
        const char *acctEnv = std::getenv("AL_RC_AUDIT_ACCT");
        if (acctEnv != nullptr && *acctEnv != '\0') {
          const char *rcEnv = std::getenv("AL_RC_AUDIT_ACCT_RC");
          const int64_t wantRc = rcEnv == nullptr ? 1 : std::strtoll(rcEnv, nullptr, 10);
          int named = 0;
          ForEachHeapObject([&](GcHeader *h) {
            if (named >= 8) {
              return;
            }
            if (IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
              return;
            }
            const int64_t rcNow = static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
            if (rcNow != wantRc || TypeNameOf(static_cast<int>(h->type)) != acctEnv) {
              return;
            }
            std::vector<std::string> holders;
            NameUnaccountedHolders(vm_, h, holders);
            // Per-surface probes: which ledger surface (if any) actually
            // holds a unit for this object. NameUnaccountedHolders covers
            // heap edges + root slots + temp roots; the registries it does
            // not search are probed here explicitly.
            auto &gci = GcCollector::instance();
            const char *surface = "none";
            if ((h->sweepGrace.load(std::memory_order_relaxed) & kPendingPinFlag) != 0) {
              surface = "pending-pin-flag";
            } else if ((h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) != 0) {
              surface = "birth-pin-flag";
            } else if ((h->sweepGrace.load(std::memory_order_relaxed) & kCandidateFlag) != 0) {
              surface = "candidate-flag";
            } else {
              std::lock_guard<std::mutex> drLock(gci.dataReleaseMutex_);
              for (GcHeader *e : gci.pendingDataReleases_) {
                if (e == h) {
                  surface = "pendingDataReleases-entry";
                  break;
                }
              }
            }
            std::fprintf(stderr, "[RC-AUDIT-ACCT] %s rc=%lld surface=%s holders:", acctEnv, (long long)rcNow, surface);
            if (holders.empty()) {
              std::fprintf(stderr, " (none named)");
            } else {
              for (const auto &hd : holders) {
                std::fprintf(stderr, " [%s]", hd.c_str());
              }
            }
            std::fprintf(stderr, "\n");
            named += 1;
          });
        }
      }
      out.ok = true;
      break;
    }

    case GcDiagOp::kAudit: {
      // Unreachable-RETAINED census: unmarked with a live refcount - the
      // exact shape the RC-only mode keeps until exit and the explicit
      // collect targets. rc<=0 unmarked objects belong to a destroy claim in
      // flight, not to the retention report.
      ForEachHeapObject([&](GcHeader *h) {
        if (h->marked.load(std::memory_order_relaxed)) {
          return;
        }
        if (IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
          return;
        }
        if ((static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag)) <= 0) {
          return;
        }
        out.unreachable += 1;
        ClassifyBucket(out.histogram, h);
      });
      out.ok = true;
      break;
    }

    case GcDiagOp::kFindCycles: {
      DIAG_TRACE("kFindCycles");
      // Island groups over the unmarked set, through the UNCHANGED
      // trial-deletion verdict (reclamation redirected into the record).
      // Collector-less builds strip gc_cycle.cc: the op refuses.
      if constexpr (!kGcCollectorsBuilt) {
        out.ok = false;
        out.error = "gc.findCycles is unavailable: this build was compiled with ALANG_NO_COLLECTORS";
        break;
      }
      const uint64_t epoch = newbornEpoch_.load(std::memory_order_relaxed);
      std::vector<CandidateEntry> snapshot;
      ForEachHeapObject([&](GcHeader *h) {
        if (h->marked.load(std::memory_order_relaxed)) {
          return;
        }
        if (IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
          return;
        }
        if ((h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) != 0) {
          return;  // the newborn net's jurisdiction
        }
        snapshot.push_back(CandidateEntry{h, epoch, 0, false});
      });
      diagIslands_ = &out.islands;
      RunTrialDeletion(snapshot, epoch, DiagNowMs());
      diagIslands_ = nullptr;
      out.islandCount = out.islands.size();
      out.ok = true;
      break;
    }

    case GcDiagOp::kRetainers:
    case GcDiagOp::kAuditObject: {
      DIAG_TRACE("kRetainers-enter");
      // The holder walk dereferences the target: a consumed round clears it
      // (and the consumption above resets the stale op), so a null here
      // means the round ran without its request - report the loss instead
      // of faulting on the null header.
      if (target == nullptr) {
        out.ok = false;
        out.error = "diagnostic round ran without its target (displaced or re-armed request)";
        break;
      }
      // Reverse-holder walk over the quiesced heap plus the root structures.
      // The target's langslot handout pin (the module call's argument) keeps
      // it alive through the round.
      out.refcount = static_cast<uint64_t>(target->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
      int64_t edges = 0;
      ForEachHeapObject([&](GcHeader *h) {
        if (h == target) {
          return;
        }
        ForEachGcChild(
          vm_, h,
          [&](const Slot &s) {
            if (s.Type() == SlotFunction || s.Type() == SlotGraph || s.Type() == SlotClass) {
              CallableExt *ext = s.GetCallable();
              if (ext == nullptr || ext->upvalues == nullptr) {
                return;
              }
              for (int i = 0; i < ext->upvalueCount; ++i) {
                struct Upvalue *uv = ext->upvalues[i];
                if (uv == nullptr || uv->closeState.load(std::memory_order_acquire) != kUvClosed) {
                  continue;
                }
                if (uv->heapValue.GcPtr() == target) {
                  edges += 1;
                  RecordUpvalueHolder(out.holders, h);
                }
              }
              return;
            }
            if (s.GcPtr() == target) {
              edges += 1;
              RecordHeapHolder(out.holders, h,
                               h->type == GcType_HeapFrame ? HeapFrameHolderDetail(h, target) : std::string());
            }
          },
          [&](GcHeader *ch, bool refHeld) {
            if (ch == target) {
              if (refHeld) {
                edges += 1;
              }
              RecordHeapHolder(out.holders, h,
                               h->type == GcType_HeapFrame ? HeapFrameHolderDetail(h, target) : std::string());
            }
          });
      });
      DIAG_TRACE("kRetainers-rootslot");
      bool rootNamed = false;
      RootMatchSink sink{target, &rootNamed, &edges};
      if (vm_ != nullptr) {
        vm_->ForEachRootSlot(sink);
      }
      if (rootNamed) {
        RecordRootHolder(out.holders);
      }
      out.expectedIn = edges;
      out.ok = true;
      break;
    }

    case GcDiagOp::kSnapshot: {
      DIAG_TRACE("kSnapshot");
      // Live-set histogram archive (everything on the heap, reachable or
      // not - the snapshot is the auditor's baseline, not a leak report).
      GcDiagSnapshot snap;
      ForEachHeapObject([&](GcHeader *h) {
        snap.total += 1;
        ClassifyBucket(snap.histogram, h);
      });
      diagSnapshotSeq_ += 1;
      snap.id = diagSnapshotSeq_;
      out.snapshotId = snap.id;
      out.histogram = snap.histogram;
      out.unreachable = snap.total;
      diagSnapshots_.push_back(std::move(snap));
      if (diagSnapshots_.size() > 8) {
        diagSnapshots_.erase(diagSnapshots_.begin(), diagSnapshots_.begin() + (diagSnapshots_.size() - 8));
      }
      out.ok = true;
      break;
    }

    case GcDiagOp::kDiff: {
      DIAG_TRACE("kDiff");
      const GcDiagSnapshot *base = nullptr;
      for (const auto &snap : diagSnapshots_) {
        if (snap.id == arg) {
          base = &snap;
          break;
        }
      }
      if (base == nullptr) {
        out.ok = false;
        out.error = "gc.diff: unknown snapshot id";
        break;
      }
      // Current histogram first, then the per-bucket delta vs the archive
      // (positive = grown since the snapshot, negative = shrunk).
      std::vector<GcDiagTypeCount> now;
      uint64_t total = 0;
      ForEachHeapObject([&](GcHeader *h) {
        total += 1;
        ClassifyBucket(now, h);
      });
      for (const auto &cur : now) {
        int64_t delta = static_cast<int64_t>(cur.count);
        for (const auto &tc : base->histogram) {
          if (tc.type == cur.type && tc.className == cur.className) {
            delta -= static_cast<int64_t>(tc.count);
            break;
          }
        }
        if (delta != 0) {
          out.histogram.push_back(GcDiagTypeCount{cur.type, cur.className, static_cast<uint64_t>(delta)});
        }
      }
      for (const auto &tc : base->histogram) {
        bool gone = true;
        for (const auto &cur : now) {
          if (cur.type == tc.type && cur.className == tc.className) {
            gone = false;
            break;
          }
        }
        if (gone && tc.count > 0) {
          out.histogram.push_back(GcDiagTypeCount{tc.type, tc.className, 0});
        }
      }
      out.unreachable = total;
      out.ok = true;
      break;
    }
  }

  {
    std::lock_guard<std::mutex> lock(diagMutex_);
    diagInFlight_ = true;  // the report is ready for TakeDiagResult
  }
}

}  // namespace vm
}  // namespace lang
