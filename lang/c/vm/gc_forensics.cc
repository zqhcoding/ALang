

// gc_forensics.cc - the kept forensics layer for collector-less builds.
//
// The mark-phase machinery (TraceSlot / MarkPush / DrainMarkStack and the
// mark-trail crash forensics) and the slab raw-scan services are shared by
// the kept crash-time forensics (the fatal-signal handler calls
// DumpMarkTrailIfActive; the dead-object busts call the holder census in
// gc_roots.cc, which drives the slab raw scans). They move here so the
// ALANG_NO_COLLECTORS strip (gc_cycle.cc / gc_full.cc) leaves them
// resolvable: in collector-less builds the machinery compiles but never
// runs (no round body reaches it). In normal builds this file simply hosts
// what used to live in gc_full.cc - one definition, unchanged code.

#include "vm/vm.h"
#include "vm/gc_children.h"
#include "vm/gc.h"
#include "vm/crash_dump.h"
#include "common/logger.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if !defined(_MSC_VER)
#include <execinfo.h>
#endif

namespace lang {
namespace vm {

namespace {

int64_t SteadyNowMsFull() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

}  // namespace

// not abort on the walk. Barrier-quiesced, single-threaded, read-only.
__attribute__((no_sanitize("address"))) int SlabAllocator::SweepLiveRawScan(uint64_t needle, uint64_t *hits,
                                                                            int maxHits) {
  // Barrier quiesced; take the page mutex so CarveNewSlot cannot extend a
  // page list mid-walk (VerifyThreadCaches runs at the same barrier).
  std::lock_guard<std::mutex> lock(pageMutex_);
  needle &= 0x0000FFFFFFFFFFFFULL;  // match NaN-boxed slot payloads, not tags
  int found = 0;
  for (size_t idx = 0; idx < buckets_.size(); ++idx) {
    const Bucket &b = buckets_[idx];
    if (b.slotSize == 0) {
      continue;
    }
    for (SlabPage *page = b.pages; page != nullptr; page = page->next) {
      const char *slots = page->Slots();
      const size_t span = b.slotsPerPage * b.slotSize;
      for (size_t off = 0; off + sizeof(uint64_t) <= span; off += alignof(std::max_align_t)) {
        // Direct load, not memcpy: ASan INTERCEPTS memcpy and validates the
        // range regardless of this function's no_sanitize, and freed slots
        // here are deliberately poisoned (the scan reads them on purpose).
        uint64_t v = *reinterpret_cast<const uint64_t *>(slots + off);
        if ((v & 0x0000FFFFFFFFFFFFULL) == needle) {
          if (found < maxHits) {
            hits[found * 2] = reinterpret_cast<uint64_t>(page);
            hits[found * 2 + 1] = static_cast<uint64_t>(slots - reinterpret_cast<const char *>(page)) + off;
          }
          ++found;
        }
      }
    }
  }
  return found;
}

// No-lock variant for the dead-object bust path (see the declaration in
// gc.h). Page-chain hops go through the safe-read primitive; slot-area reads
// are plain copies (pages stay mapped; the ASan shadow is disabled on the
// caller because freed slots are read deliberately).
__attribute__((no_sanitize("address"))) int SlabAllocator::SweepLiveRawScanUnlocked(uint64_t needle, uint64_t *hits,
                                                                                    int maxHits) {
  needle &= 0x0000FFFFFFFFFFFFULL;  // match NaN-boxed slot payloads, not tags
  int found = 0;
  for (size_t idx = 0; idx < buckets_.size(); ++idx) {
    const Bucket &b = buckets_[idx];
    if (b.slotSize == 0) {
      continue;
    }
    SlabPage *page = b.pages;
    while (page != nullptr) {
      SlabPage *next = nullptr;
      if (!SafeReadQword(reinterpret_cast<uintptr_t>(page), reinterpret_cast<uint64_t *>(&next))) {
        break;  // chain unreadable (concurrently retired): stop this bucket
      }
      const char *slots = page->Slots();
      const size_t span = b.slotsPerPage * b.slotSize;
      for (size_t off = 0; off + sizeof(uint64_t) <= span; off += alignof(std::max_align_t)) {
        // Direct load, not memcpy: ASan INTERCEPTS memcpy and validates the
        // range regardless of this function's no_sanitize, and freed slots
        // here are deliberately poisoned (the scan reads them on purpose).
        uint64_t v = *reinterpret_cast<const uint64_t *>(slots + off);
        if ((v & 0x0000FFFFFFFFFFFFULL) == needle) {
          if (found < maxHits) {
            hits[found * 2] = reinterpret_cast<uint64_t>(page);
            hits[found * 2 + 1] = static_cast<uint64_t>(slots - reinterpret_cast<const char *>(page)) + off;
          }
          ++found;
        }
      }
      page = next;
    }
  }
  return found;
}

void GcCollector::MarkPush(GcHeader *obj) {
  if (obj == nullptr || obj->marked.load(std::memory_order_relaxed)) {
    return;
  }
  // AL_MARK_VERIFY push-time guard: the pushed pointer must be a REGISTERED
  // GC object. A raw SlabAlloc container buffer pushed as a "header" takes
  // its marked=true write on the buffer's second slot - corrupting a live
  // slot payload (the +1 misaligned-pointer crash family) - and a freed
  // slot's canary paint (which covers the stamp byte) means a stale push.
  // Checked BEFORE the marked write so the bust catches the corruptor with
  // the push-provenance ring intact.
  static const bool pushVerifyOn = std::getenv("AL_MARK_VERIFY") != nullptr;
  if (pushVerifyOn && *(reinterpret_cast<const uint8_t *>(obj) + 9) != kRegisteredStamp) {
    ReportMarkDead(obj, "mark push of unregistered memory (raw container buffer or freed slot)");
    return;
  }
  obj->marked.store(true, std::memory_order_relaxed);
  markPushRingObj_[markPushRingIdx_ % kMarkPushRingLen] = obj;
  markPushRingBy_[markPushRingIdx_ % kMarkPushRingLen] = markCurrentObj_;
  ++markPushRingIdx_;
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
  uint64_t markTicks = 0;
  const int64_t markStart = SteadyNowMsFull();
  // AL_MARK_VERIFY=1: pop-time stale-reference detector (see
  // CheckMarkedObjectAlive). The trail ring and the active flag are
  // unconditional - they feed the fatal-signal forensics path.
  static const bool markVerifyOn = std::getenv("AL_MARK_VERIFY") != nullptr;
  markPhaseActive_ = true;
  while (!markStack_.empty() || !markCallableStack_.empty()) {
    ++markTicks;
    if ((markTicks & 1023) == 0) {
      collectProgress_.fetch_add(1, std::memory_order_relaxed);
    }
    if (!markStack_.empty()) {
      GcHeader *obj = markStack_.back();
      markStack_.pop_back();
      markTrail_[markTrailIdx_ % kMarkTrailLen] = obj;
      ++markTrailIdx_;
      if (markVerifyOn) {
        CheckMarkedObjectAlive(obj);
      }
      markCurrentObj_ = obj;
      MarkProcessOne(obj);
      markCurrentObj_ = nullptr;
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
      if (uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
        MarkPushSlot(uv->heapValue);
      } else if (uv->stackPtr != nullptr) {
        MarkPushSlot(*uv->stackPtr);
      }
    }
  }
  for (auto *ext : processed) {
    ext->traceInProgress = false;
  }
  roundAcc_.markMs = SteadyNowMsFull() - markStart;
  markPhaseActive_ = false;
}

// AL_MARK_VERIFY detector: a popped mark-stack object whose slot looks freed
// (ASan poison over the payload, or the free-site canary at [8..16)) is a
// live reference to dead memory - the premature-release family caught at
// mark time, in the collector's own context, before the attrs walk faults
// with no trail. All ALang threads are parked at the barrier while this
// runs, so the slot state is stable and the bust is decisive.
void GcCollector::CheckMarkedObjectAlive(GcHeader *obj) {
  if (slab_.MarkVerifyLooksFreed(obj)) {
    ReportMarkDead(obj, "freed slot popped off the mark stack (stale live reference)");
    return;
  }
  // Reachable-but-unreferenced: GcNew births objects at rc=0, but every
  // storing slot refs on insert, so a REACHED object carries at least its
  // referer's count - data structs included, whose owning Object now pins
  // them with a real reference (Object::Set*Data). All ALang threads are
  // parked here and mid-round destroys are claim-flagged, so rc==0 without
  // the flag means the reference that reached this object was never
  // accounted - the missing GcRef face (leaks now, use-after-free once the
  // sweep grace expires).
  int rc = obj->refcount.load(std::memory_order_relaxed);
  if ((rc & ~kInternedFlag) == 0 && !IsInterned(obj) && obj->type != GcType_List && obj->type != GcType_Dict &&
      obj->type != GcType_Set && (obj->sweepGrace.load(std::memory_order_relaxed) & kDestroyDeferredFlag) == 0) {
    ReportMarkDead(obj, "reachable object with refcount 0 (unaccounted live reference)");
  }
}

// Controlled bust for a mark-phase stale reference: dump everything the
// crash-dump layer knows about the dead object plus the mark trail that
// reached it, then exit. Mirrors SlabAllocator::BustDeadUnref's emitter
// chain so the two faces share the offline symbolication flow.
void GcCollector::ReportMarkDead(GcHeader *obj, const char *reason) {
  char buf[256];
  CrashDumpBegin("mark reached a freed slab slot (premature-release family)");
  std::snprintf(buf, sizeof(buf), "[MARKDEAD] %s\n", reason);
  CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[MARKDEAD] victim=%p\n", static_cast<void *>(obj));
  CrashEmitStr(buf);
  uint64_t w = 0;
  for (int off = 0; off < 64; off += 8) {
    if (SafeReadQword(reinterpret_cast<uintptr_t>(obj) + off, &w)) {
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  +%03d: %016llx\n", off, (unsigned long long)w);
    } else {
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  +%03d: <unmapped>\n", off);
    }
    CrashEmitStr(buf);
  }
  DumpMarkTrail();
  // Native backtrace of the pushing/busting context: names the exact caller
  // (the roots-walk edge or MarkProcessOne surface that produced the bad
  // push). POSIX-only, mirroring BustDeadUnref's capture.
#if !defined(_MSC_VER)
  {
    void *frames[24];
    int n = backtrace(frames, 24);
    CrashEmitStr("[MARKDEAD] bust-site backtrace (raw pc, symbolize with the image slide):\n");
    for (int i = 0; i < n; ++i) {
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  mark[%d] pc=0x%011llx\n", i,
                    (unsigned long long)reinterpret_cast<uintptr_t>(frames[i]));
      CrashEmitStr(buf);
    }
    uint64_t cur0 = 0;
    bool curOk = markCurrentObj_ != nullptr && SafeReadQword(reinterpret_cast<uintptr_t>(markCurrentObj_), &cur0);
    std::snprintf(buf, sizeof(buf), "[MARKDEAD] markCurrentObj=%p hdr=%s%016llx\n", (void *)markCurrentObj_,
                  curOk ? "" : "!", (unsigned long long)cur0);
    CrashEmitStr(buf);
  }
#endif
  // Push provenance: which object's processing pushed the victim (or a root,
  // when by==nullptr). Names the exact parent whose slot/field reached it.
  {
    size_t live = markPushRingIdx_ < kMarkPushRingLen ? markPushRingIdx_ : kMarkPushRingLen;
    size_t start = markPushRingIdx_ - live;
    CrashEmitStr("[MARKDEAD] push provenance ring (matching victim):\n");
    for (size_t k = 0; k < live; ++k) {
      size_t slot = (start + k) % kMarkPushRingLen;
      if (markPushRingObj_[slot] != obj) {
        continue;
      }
      uint64_t by0 = 0;
      bool ok =
        markPushRingBy_[slot] != nullptr && SafeReadQword(reinterpret_cast<uintptr_t>(markPushRingBy_[slot]), &by0);
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  push#%zu obj=victim by=%p byHdr=%s%016llx\n", start + k,
                    static_cast<void *>(markPushRingBy_[slot]), ok ? "" : "!", (unsigned long long)by0);
      CrashEmitStr(buf);
    }
    CrashEmitStr("[MARKDEAD]  (by=nullptr means a root push)\n");
    // Pusher payload dump: the pusher's child surfaces name which buffer
    // held the bad slot (List elements / Object data fields / Dict entries).
    {
      size_t live = markPushRingIdx_ < kMarkPushRingLen ? markPushRingIdx_ : kMarkPushRingLen;
      size_t start = markPushRingIdx_ - live;
      GcHeader *pusher = nullptr;
      for (size_t k = live; k > 0; --k) {
        size_t slot = (start + k - 1) % kMarkPushRingLen;
        if (markPushRingObj_[slot] == obj) {
          pusher = markPushRingBy_[slot];
          break;
        }
      }
      if (pusher != nullptr) {
        std::snprintf(buf, sizeof(buf), "[MARKDEAD] pusher=%p payload dump:\n", static_cast<void *>(pusher));
        CrashEmitStr(buf);
        uint64_t q[16];
        for (int i = 0; i < 16; ++i) {
          q[i] = 0;
          SafeReadQword(reinterpret_cast<uintptr_t>(pusher) + i * 8, &q[i]);
        }
        for (int i = 0; i < 16; ++i) {
          std::snprintf(buf, sizeof(buf), "[MARKDEAD]  pusher+%03d: %016llx\n", i * 8, (unsigned long long)q[i]);
          CrashEmitStr(buf);
        }
        uint32_t ptype = static_cast<uint32_t>(q[0] >> 32);
        if (ptype == GcType_List) {
          // List: header(32) + elements{begin,end,cap} + intElements{...} + intMode
          const uint64_t begin = q[4], end = q[5], cap = q[6];
          std::snprintf(buf, sizeof(buf),
                        "[MARKDEAD]  List.elements begin=%016llx end=%016llx cap=%016llx count=%lld\n",
                        (unsigned long long)begin, (unsigned long long)end, (unsigned long long)cap,
                        begin != 0 && end >= begin ? (long long)((end - begin) / 8) : -1);
          CrashEmitStr(buf);
          for (int i = 0; i < 24; ++i) {
            uint64_t w = 0;
            if (begin != 0 && SafeReadQword(begin + i * 8, &w)) {
              std::snprintf(buf, sizeof(buf), "[MARKDEAD]   elem[%d] @%llx: %016llx\n", i,
                            (unsigned long long)(begin + i * 8), (unsigned long long)w);
              CrashEmitStr(buf);
            }
          }
        }
      }
    }
  }
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitSweepLiveCrashTrace();
  EmitVictimFreeHistory(reinterpret_cast<uint64_t>(obj));
  memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(obj));
  memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  VM::DumpDeadObjectHolders(obj);
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

// Emit the mark-trail ring (oldest first, safe-read headers) and the pending
// mark-stack frontier. Called from the controlled bust above and from the
// fatal-signal dump path (DumpMarkTrailIfActive) - the ring's most recent
// entry is the object being processed when the fault hit.
void GcCollector::DumpMarkTrail() {
  char buf[256];
  size_t live = markTrailIdx_ < kMarkTrailLen ? markTrailIdx_ : kMarkTrailLen;
  size_t start = markTrailIdx_ - live;
  std::snprintf(buf, sizeof(buf), "[MARKTRAIL] last %zu processed mark objects (oldest first):\n", live);
  CrashEmitStr(buf);
  for (size_t k = 0; k < live; ++k) {
    GcHeader *h = markTrail_[(start + k) % kMarkTrailLen];
    uint64_t w0 = 0;
    uint64_t w1 = 0;
    bool ok0 = SafeReadQword(reinterpret_cast<uintptr_t>(h), &w0);
    bool ok1 = SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &w1);
    std::snprintf(buf, sizeof(buf), "[MARKTRAIL]  #%zu obj=%p hdr0=%s%016llx hdr1=%s%016llx\n", start + k,
                  static_cast<void *>(h), ok0 ? "" : "!", (unsigned long long)w0, ok1 ? "" : "!",
                  (unsigned long long)w1);
    CrashEmitStr(buf);
  }
  size_t frontier = markStack_.size() < 64 ? markStack_.size() : 64;
  std::snprintf(buf, sizeof(buf), "[MARKTRAIL] pending frontier (top first, %zu of %zu):\n", frontier,
                markStack_.size());
  CrashEmitStr(buf);
  for (size_t k = 0; k < frontier; ++k) {
    GcHeader *h = markStack_[markStack_.size() - 1 - k];
    uint64_t w0 = 0;
    bool ok0 = SafeReadQword(reinterpret_cast<uintptr_t>(h), &w0);
    std::snprintf(buf, sizeof(buf), "[MARKTRAIL]  f%zu obj=%p hdr0=%s%016llx\n", k, static_cast<void *>(h),
                  ok0 ? "" : "!", (unsigned long long)w0);
    CrashEmitStr(buf);
  }
}

void GcCollector::DumpMarkTrailIfActive() {
  if (!markPhaseActive_) {
    return;
  }
  DumpMarkTrail();
  // The trail's most recent entry is the object whose processing faulted:
  // run the full victim-history chain on it so the fatal-signal path matches
  // the controlled bust's evidence (free/ref history + holder census).
  if (markTrailIdx_ > 0) {
    GcHeader *last = markTrail_[(markTrailIdx_ - 1) % kMarkTrailLen];
    EmitVictimFreeHistory(reinterpret_cast<uint64_t>(last));
    memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(last));
    VM::DumpDeadObjectHolders(last);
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

void GcCollector::TraceCallableExt(CallableExt *ext) {
  if (ext != nullptr && ext->upvalues != nullptr) {
    markCallableStack_.push_back(ext);
  }
}

// Process one object off the mark worklist: mark it and push its children.
// Deferred marking (explicit worklist instead of recursion) keeps the mark
// phase safe for arbitrarily deep object graphs - the parallel runtime can
// legitimately build chains thousands of levels deep (e.g. module-var slots
// holding coroutine handles across an iteration loop), which overflowed the
// 8MB main-stack when marking recursed.
void GcCollector::MarkProcessOne(GcHeader *obj) {
  // The per-type child walk is the SHARED enumeration in gc_children.h - the
  // forensic mark and the production cycle collector must never disagree on
  // edge coverage. ContainerGuard scoping, walk order, and the refHeld edge
  // classification live there; the mark ignores the flag (everything
  // reachable is traced).
  ForEachGcChild(vm_, obj, [this](const Slot &s) { MarkPushSlot(s); }, [this](GcHeader *h, bool) { MarkPush(h); });
}

}  // namespace vm
}  // namespace lang
