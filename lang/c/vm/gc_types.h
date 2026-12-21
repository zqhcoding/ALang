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

#ifndef __VM_GC_TYPES_H__
#define __VM_GC_TYPES_H__

#include "vm/gc_weak.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32)
#include <pthread.h>
#include <sys/mman.h>
#endif
#include "common/tsan_annotate.h"
#include "common/utf8.h"
#include "vm/crash_dump.h"
#include "vm/memdbg.h"
#ifdef __linux__
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace lang {
namespace vm {

class GcCollector;
struct CallableExt;
class VM;  // Forward declaration (defined in vm.h)

// Minimal thread identity for slab diagnostics (GetTidStr lives behind
// coro_internal.h, which cannot be included from here).
inline unsigned long long SlabDiagTid() {
#ifdef _WIN32
  return 0;
#else
  // pthread_t is an opaque pointer type on Apple platforms but an unsigned
  // long integer on Linux, so neither cast family fits both: go numeric on
  // integer pthread_t platforms and reinterpret on pointer ones.
#if defined(__APPLE__)
  return reinterpret_cast<unsigned long long>(pthread_self());
#else
  return static_cast<unsigned long long>(pthread_self());
#endif
#endif
}

// Coroutine-lifecycle trace (GC root debugging): env-gated stderr lines
// ("[COROTRACE] ...") for coroutine create / sweep-free / destroy / unblock,
// so a GC root coverage hole (a waiting coroutine swept while a native I/O
// wait still holds its raw pointer) can be identified from a log. Zero cost
// when AL_CO_TRACE is unset.
inline bool CoroTraceEnabled() {
  static const bool on = std::getenv("AL_CO_TRACE") != nullptr;
  return on;
}

// ========== Forward declarations of types that embed GcHeader ==========

struct Slot;  // Forward declaration (defined in vm.h)
struct Object;
struct List;
struct Dict;
struct Set;
struct GcString;
struct GcBytes;

// ========== GcType enum (generated from gc_type.list) ==========

#define GCTYPE(t) GcType_##t,
enum GcType {
#include "vm/gc_type.list"
  GcType_Count
};
#undef GCTYPE

// ========== GcHeader embedded as first field in all GC-managed types ==========

struct GcHeader {
  // Atomic so refcounts stay correct once coroutine execution moves across
  // scheduler threads (shared-heap parallel runtime). The interned flag
  // (kInternedFlag) lives in bit 30 and participates in the same word:
  // interned strings therefore never reach a raw count of 0 and are exempt
  // from the free path (see GcUnref).
  std::atomic<int> refcount;
  GcType type;
  // Mark bit: written by the barrier collector (ClearAllMarks / mark walk /
  // sweep clear, all barrier-thread) and by GcNew on the allocating thread
  // before the object is published to the all-objects list. Atomic because
  // the registering thread's store and a concurrent barrier walk's plain
  // read of a neighboring header are otherwise an unsynchronized pair the
  // race detector flags (TSan race family, gc ref-op audits); relaxed
  // ordering suffices - the register mutex provides the publication edge
  // for the list itself, and the mark bit is only ever advisory here.
  std::atomic<bool> marked;
  // Sweep grace (bits 0..30): rounds an unmarked object with a live refcount
  // already survived. Such an object is either an RC cycle (collected once
  // the grace expires) or held by C++ memory the root walk cannot trace
  // (freeing it under that holder is the premature-sweep UAF family). Bit 31
  // doubles as the round-active destroy claim: GcUnref sets it (relaxed)
  // before the owning fetch_sub whenever a barrier GC round is in flight -
  // the destroy that reaches zero is deferred into EndSweep, and the sweep
  // walk skips rc==0 objects whose destroy another thread already claimed.
  // The fetch_sub's acq_rel release publishes the claim to a walk that
  // acquires rc==0. Atomic because the claim writer runs on arbitrary
  // threads while the sweep (single barrier thread) counts the low bits.
  std::atomic<uint32_t> sweepGrace{0};
  GcHeader *prev;
  GcHeader *next;
};

static constexpr int kInternedFlag = 0x40000000;
// GcHeader::sweepGrace bit 31: a barrier-round destroy claim (see GcUnref).
static constexpr uint32_t kDestroyDeferredFlag = 0x80000000u;
// Mask of the FULL-mode grace counter bits. The counter occupies bits 0..1
// ONLY (values 0..2 - the grace branch stops incrementing at 2): the old
// encoding let the counter borrow the whole low half of the word, and the
// keep stamp (the value 100 = 0x64) then set kPendingPinFlag (0x20) as a
// side effect. A data child stamped that way carried a phantom pending-pin
// bit: its wrapper's death defer hit the dedup early-return, never queued a
// release entry, and the deferred pin unit wedged the child's refcount at 1
// forever while the verdict loop silently skipped the stamped object every
// round (the FULL-gate grace accumulation: ~38k stuck Lists in the
// nested-container churn scenario).
static constexpr uint32_t kSweepGraceCounterMask = 0x00000003u;
// Keep-alive stamp for grace-expired objects the island verdict proved alive
// (a marked holder, or a holder-less node whose reference lives in C++
// memory). A dedicated flag bit ABOVE every other sweepGrace flag so that
// stamping can never synthesise a pending-pin / pending-registration /
// candidate bit, and so the stamp's own check cannot be fooled by flag
// combinations. The proof does not expire: only the rc path frees the
// object, the round its real holder releases it.
static constexpr uint32_t kSweepKeepFlag = 0x00000100u;
// Cycle-collector mode reuses the sweepGrace word for per-round node state
// (the 2-round grace counter is a mark-sweep concept and unused there):
// bits 0..1 = trial-deletion color (0 white / 1 grey / 2 black),
// bit 2 = birth pin (newborn net, see GcNew), bit 3 = temp-root pin.
static constexpr uint32_t kColorMask = 0x00000003u;
static constexpr uint32_t kColorGrey = 0x00000001u;
static constexpr uint32_t kColorBlack = 0x00000002u;
static constexpr uint32_t kBirthPinFlag = 0x00000004u;
static constexpr uint32_t kTempRootPinFlag = 0x00000008u;
// sweepGrace bit 4: the header is in the candidate buffer (dedup key and
// round-time liveness filter - FreeObject clears it, so an entry whose
// object died before the round is recognized and skipped).
static constexpr uint32_t kCandidateFlag = 0x00000010u;
// sweepGrace bit 5: the header has a pending deferred data-child release
// (DeferDataChildRelease). Same liveness-filter discipline as the candidate
// flag: FreeObject clears it, so a drain entry whose object was collected
// by the same round's sweep/verdict is recognized and skipped instead of
// unrefing freed memory.
static constexpr uint32_t kPendingPinFlag = 0x00000020u;
// sweepGrace bit 6: the header's all-objects registration is PARKED in
// pendingRegistrations_ (allocated mid-sweep, spliced at EndSweep) - its
// prev/next are NOT yet list links (stale slab memory). FreeObject checks
// this before the unlink: a parked object freed before its splice must skip
// the unlink (null/garbage prev would fault at +0x18) and let EndSweep's
// splice skip it too; EndSweep clears the flag for entries it actually
// splices so later frees unlink normally.
static constexpr uint32_t kPendingRegFlag = 0x00000040u;
// sweepGrace bit 7: the object is a MODULE NAMESPACE (source import, entry
// script, native module). Namespaces live for the whole VM lifetime and are
// the roots of the module graphs - the trial-deletion collector must treat
// them as structural anchors exactly like interned strings: never buffered
// as candidates, never visited into the scanned subgraph, never islanded.
// The historical liveness anchors ("moduleCache_ and GC tracing") only cover
// CACHED imports - pairCount>0 imports and namespaces whose only real refs
// sit inside GC nodes (frames, other namespaces' attrs) were collectable,
// and one wrong verdict reclaimed the whole import graph (the 748-object
// island wave: live UAFs at attr loads and declares after a cycle round).
static constexpr uint32_t kModuleNsFlag = 0x00000080u;
// sweepGrace bit 9: the header is CONDEMNED - its last refcount unit was
// released and the destroy cascade owns it. Set synchronously in the
// destroy path before the weak-registry clear, and at FreeObject for the
// collector-driven frees (island members, sweep victims) whose refcount is
// still positive. The weak upgrade checks it under the target's shard lock:
// a condemned target never hands out a unit. Cleared by FreeObject's flag
// cleanup so a recycled slot does not inherit the bit.
static constexpr uint32_t kWeakDyingFlag = 0x00000200u;
// sweepGrace bit 10: the header has (or once had) at least one weak
// referer. Set at Attach, never cleared while alive - a stale bit costs one
// empty registry lookup on the death path. Lets FreeObject skip the shard
// lock entirely for objects nobody ever weak-referenced.
static constexpr uint32_t kWeakReferedBit = 0x00000400u;
// sweepGrace bit 11: the header sits in the deferred method-finalize queue
// (FinalizeOrDefer). One flag, one entry, one run: the destroy cascade's
// defer path dedups on it, the drain skips entries whose object the same
// drain's cascades already freed, and a recycled slot must not inherit it
// (FreeObject clears it with the other liveness flags). The queue owns one
// retained refcount unit while the flag stands, so a flagged object cannot
// be re-condemned behind the drain's back through the rc path.
static constexpr uint32_t kPendingFinalizeFlag = 0x00000800u;
// sweepGrace bit 12: the object's native __finalize dispatch already ran
// once. Set by the native dispatch right before the run; the destroy paths
// consult it so a resurrected object's eventual real drop (and the
// completion cascade) does not re-run the finalizer. One run per lifetime,
// matching the method-form queue's one-entry-one-run ticket. Cleared by
// FreeObject with the other liveness flags so a recycled slot does not
// inherit it.
static constexpr uint32_t kFinalizeRanFlag = 0x00001000u;
// sweepGrace bit 13: the container is TRACKED (has observer callbacks
// registered). Read on every container read/write fast path: one relaxed
// load-and-mask. The observer payloads themselves live on the container
// data struct (see ObserverData in value_types.h).
static constexpr uint32_t kContainerTrackedFlag = 0x00002000u;
// sweepGrace bit 14: the object carries at least one native-data wrap
// binding (the module API's Wrap entry). The destroy paths consult it to
// skip the wrap-registry lookup for objects that carry none; the registry
// clears it when the object's last binding is detached or dispatched.
// Cleared by FreeObject with the other liveness flags so a recycled slot
// does not inherit it.
static constexpr uint32_t kNativeWrapFlag = 0x00004000u;
// Registered-object stamp: RegisterObject writes this into the GcHeader
// padding byte at offset 9 (between `marked` and `sweepGrace` - the canary
// remnants observed there prove nothing else touches it on live objects).
// The AL_MARK_VERIFY push check rejects mark pushes of memory that never was
// a registered object: a raw SlabAlloc container buffer pushed as a "header"
// gets its marked=true write landed on the buffer's second slot, corrupting
// a live slot payload (the +1 misaligned-pointer crash family), and a freed
// slot's canary paint overwrites the stamp, catching stale pushes too.
inline constexpr uint8_t kRegisteredStamp = 0x5A;
// Candidate-entry generation: lives in the GcHeader padding at offsets
// 10..11 (between `marked` and `sweepGrace`; placement-new preserves it).
// FreeObject bumps it on every free, so a candidate entry carrying
// generation G can only still name the SAME object while its slot was never
// freed. The cycle round compares entry generation vs header generation to
// retire entries whose object was eagerly un-pinned and freed (see
// GcUnrefImpl's candidate-pin floor): the registered stamp alone cannot
// detect a freed-then-REUSED slot - the free-site canary exists only in
// forensic builds and a re-registered occupant re-stamps 0x5A.
inline uint16_t CandidateGenOf(const GcHeader *h) {
  uint16_t gen;
  std::memcpy(&gen, reinterpret_cast<const uint8_t *>(h) + 10, sizeof(gen));
  return gen;
}

inline bool IsInterned(const GcHeader *h) {
  return h != nullptr && (h->refcount.load(std::memory_order_relaxed) & kInternedFlag) != 0;
}

inline void SetInterned(GcHeader *h) {
  if (h != nullptr) {
    h->refcount.fetch_or(kInternedFlag, std::memory_order_relaxed);
  }
}

// ========== GcRef / GcUnref ==========

// Collector mode selector, fixed at process start (AL_GC_MODE). Literal
// values are primary; the numeric aliases 0/1/2 mirror the AL_VM_WATCHDOG
// on/1 precedent.
//
//   rc (default, alias 0) - pure refcounting. Candidate capture and both
//     collectors are off; every requested round runs as a drain-only round
//     (newborn prune + allocator drains). RC is the reclamation main path
//     and the newborn net (birth pin + prune) still saves abandoned
//     half-built temporaries. A refcount-positive island is retained until
//     exit - the AL_GC_STATS report/preserve/strict diagnostics surface it
//     instead of reclaiming it.
//   cycle (alias 1) - production cycle collector. RC stays the main path;
//     the collector runs candidate capture + trial deletion and reclaims
//     refcount-positive islands only (gc_cycle.cc).
//   full (alias 2) - the forensic global mark-sweep (gc_full.cc). The
//     mem_suite leak verdicts pin this mode: everything reachable from the
//     roots survives and everything else is reclaimed, so the RSS-slope /
//     live-floor verdicts measure true application retention.
//
// The newborn net and the temp-root pins gate on "not full" rather than
// "cycle": they belong to the RC reclamation path (an abandoned newborn
// would otherwise never die), while the candidate buffer and the trial
// deletion are collector machinery. Unknown values fail fast - a silently
// mis-selected collector invalidates every memory verdict a session
// produces.
enum class GcMode { kRc, kCycle, kFull };

inline GcMode GcCollectorMode() {
  static const GcMode mode = [] {
    const char *v = std::getenv("AL_GC_MODE");
    if (v == nullptr || v[0] == '\0') {
      return GcMode::kRc;
    }
#ifdef ALANG_NO_COLLECTORS
    // Collector-less build (ALANG_NO_COLLECTORS): the collectors are not in
    // the binary, so a cycle/full request cannot be honored - fail fast
    // instead of silently running pure rc under a mis-leading selector.
    if (std::strcmp(v, "rc") == 0 || std::strcmp(v, "0") == 0) {
      return GcMode::kRc;
    }
    std::fprintf(stderr, "alang: AL_GC_MODE='%s' is unavailable: this build was compiled with ALANG_NO_COLLECTORS\n",
                 v);
    std::abort();
#else
    if (std::strcmp(v, "rc") == 0 || std::strcmp(v, "0") == 0) {
      return GcMode::kRc;
    }
    if (std::strcmp(v, "cycle") == 0 || std::strcmp(v, "1") == 0) {
      return GcMode::kCycle;
    }
    if (std::strcmp(v, "full") == 0 || std::strcmp(v, "2") == 0) {
      return GcMode::kFull;
    }
    std::fprintf(stderr, "alang: AL_GC_MODE='%s' is not one of rc|cycle|full (aliases 0|1|2)\n", v);
    std::abort();
#endif
  }();
  return mode;
}

// Round kinds a collection request can carry. The process mode (GcMode)
// decides the kind of AUTOMATIC rounds (threshold/pressure driven); explicit
// requests (the upcoming gc module's collect) carry their own kind and bypass
// the mode dispatch - that is what makes gc.collect("cycle") usable in rc
// mode as the user's break-a-cycle tool.
//
//   kDrain - allocator hygiene only (newborn prune + dead-upvalue reap +
//     deferred frees + trapped-page release). The rc mode's automatic kind.
//   kCycle - trial deletion over the candidate subgraph (gc_cycle.cc).
//   kFull  - forensic global mark-sweep (gc_full.cc).
//   kDiag  - read-only diagnostic round (gc.audit family; reserved, no body
//     yet - the diagnostics land with the gc module's audit surface).
enum class GcRoundKind { kDrain, kCycle, kFull, kDiag };

// Dead-object ref probe: defined after GcCollector (needs the slab). The
// early-declared inline keeps the GcRef hot path a single cached-bool branch
// in forensics builds and nothing in release.
inline void GcRefDeadProbe(GcHeader *h);
// Implemented after GcCollector (needs the singleton for the destroy path);
// forward-declared so the collector's own pin helpers can call it.
inline void GcUnrefImpl(GcHeader *h, bool trackCandidate);
inline void GcUnrefNoCandidate(GcHeader *h);
// Newborn-net first-reference release (see GcRef): out-of-line in gc.cc
// (GcRef sits before the GcCollector definition). Erases the registry entry
// and releases the birth pin's refcount unit under the registry mutex.
void GcReleaseNewbornPin(GcHeader *h);

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_TYPES_H__
