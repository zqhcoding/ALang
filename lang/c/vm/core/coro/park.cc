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

// Coroutine park/wake registry: the native-call park path (CoroBlock),
// the I/O completion wake path (CoroUnblock/CoroForceWake) and the
// native-park bookkeeping, extracted verbatim from vm.cc.

#include "vm/vm.h"
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include "common/logger.h"
#include "vm/core/coro/coro_internal.h"

#include <mutex>

// Caller return address for crash traces. MSVC spells the builtin
// _ReturnAddress() (intrin.h); gcc/clang use __builtin_return_address.
#if defined(_MSC_VER)
#define AL_RETURN_ADDRESS() _ReturnAddress()
#else
#define AL_RETURN_ADDRESS() __builtin_return_address(0)
#endif
#include <vector>

namespace lang {
namespace vm {

void *VM::SnapshotNativeWaitContext(HeapFrame *hf) {
  // Consistent (wrapped, coroNativeContext / entry->ctx) snapshot: the pair
  // and the entry dereference pair with CoroUnblock's unwrap+delete, which
  // runs under parkedCorosMutex_. Readers holding only earlyWakeMutex_ (the
  // slice-end staged-wake replay) used to dereference under that lock alone
  // and could read freed memory when a concurrent CoroUnblock deleted the
  // entry. parkedCorosMutex_ nests inside earlyWakeMutex_ (the inverse order
  // never occurs - see CoroUnblock's staging block), so callers already
  // holding earlyWakeMutex_ may call this inside its critical section.
  if (hf == nullptr) {
    return nullptr;
  }
  std::lock_guard<std::mutex> parkLock(parkedCorosMutex_);
  // Acquire load pairs with the release publish in ApiCoroBlockWithCleanup /
  // ApiCoroBlockWithAbandon: the entry's fields are written before that
  // store and no lock edge orders this read against the publishing park.
  void *pending = hf->coroNativeContext.load(std::memory_order_acquire);
  if (pending != nullptr && hf->coroNativeContextWrapped.load(std::memory_order_relaxed)) {
    pending = static_cast<CoroNativeContextEntry *>(pending)->ctx;
  }
  return pending;
}

int VM::CoroUnblock(HeapFrame *hf, void *io_context) {
  // Reject null frames: a stale waiter entry must never reach the state
  // reads below (the null-unguarded deref turned a queued nullptr into a
  // crash instead of a no-op).
  if (hf == nullptr) {
    return 1;
  }
  if (CoroTraceEnabled()) {
    const char *codeName = "?";
    if (!hf->stack.empty()) {
      const auto &top = hf->stack[static_cast<size_t>(hf->stackDepth) - 1];
      if (top.code >= 0 && static_cast<size_t>(top.code) < codes().size()) {
        codeName = codes()[static_cast<size_t>(top.code)].name.c_str();
      }
    }
    // _dyld_get_image_vmaddr_slide is macOS-only (mach-o/dyld.h); other
    // platforms report the unsnapped caller address (slide 0).
#if defined(__APPLE__)
    unsigned long imgSlide = (unsigned long)_dyld_get_image_vmaddr_slide(0);
#else
    unsigned long imgSlide = 0UL;
#endif
    std::fprintf(stderr,
                 "[COROTRACE %lld] unblock hf=%p id=%llu state=%d gen=%d ctx=%p code=%s caller=%p slide=%lx tid=%s\n",
                 (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count() %
                             1000000),
                 (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state, (int)hf->isGenerator, io_context,
                 codeName, AL_RETURN_ADDRESS(), imgSlide, GetTidStr().c_str());
  }
  // Deliver ONLY to a matching pending wait. The coroutine owns a single
  // (retryPc, coroNativeContext) wait slot; a wakeup whose io_context does
  // not match the pending wait belongs to a DIFFERENT logical wait (e.g. the
  // coroutine is parked on the cooperative-stdout lock inside a chunk
  // callback invoked by an earlier resume of this very stream). Hijacking it
  // rewound the wrong pc and re-dispatched with a foreign context - observed
  // as "not enough slots for CallMethodImm", a faulted coroutine, and a
  // later UAF when stale wakeups wrote into the freed frame. Reject instead;
  // the module re-posts the wakeup until the coroutine is back on its wait.
  bool becameWaiting = false;
  if (hf->state != CORO_WAITING) {
    // Early completion: the wake fired before the target published
    // CORO_WAITING. Two shapes arrive here: a module context (arm-then-park
    // native call) and an internal one-shot wake (timer / stdin / stdout
    // lock, io_context == nullptr). The internal shape has no re-posting
    // waker - dropping it loses the one-shot timer forever and the coroutine
    // parks for good. Stage either shape under earlyWakeMutex_ (the parking
    // thread holds it across wait-slot install and the WAITING publication,
    // so this decision sees one consistent side: either the wait became
    // observable - deliver normally - or it never will for this completion -
    // stage it; the park teardown flush replays it through the normal resume
    // path).
    std::lock_guard<std::mutex> lk(earlyWakeMutex_);
    if (hf->state == CORO_WAITING) {
      becameWaiting = true;
    } else if (hf->state == CORO_RUNNING) {
      RecordEarlyWake(hf, io_context);
    } else if (hf->nativeParkAbandoned) {
      // Late completion for an abandoned native park: the frame stayed
      // pinned in the registry precisely for this arrival. Consume the
      // abandonment (drop the pin) and reject the wake - the finished frame
      // never re-arms its wait. parkedCorosMutex_ nests inside
      // earlyWakeMutex_ here; the inverse order never occurs.
      ReleaseAbandonedPark(hf);
    }
    if (!becameWaiting) {
      LOG_D << "CoroUnblock: early-wake staged hf=" << (void *)hf << " state=" << CoroStateStr(hf->state);
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] unblock-staged hf=%p id=%llu state=%d ctx=%p\n", (void *)hf,
                     (unsigned long long)hf->logCoroId, (int)hf->state, io_context);
      }
      return 1;
    }
  }
  void *pending = SnapshotNativeWaitContext(hf);
  if (pending != io_context) {
    // Pending null = parked via plain CoroBlock (timer / stdin / stdout-lock
    // / wg.wait): those are woken internally with io_context == nullptr, so a
    // module context never matches them. Pending non-null with a different
    // context = a different native module's wait.
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] unblock-reject(foreign) hf=%p id=%llu pending=%p ctx=%p\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, pending, io_context);
    }
    LOG_D << "CoroUnblock: rejected foreign wait hf=" << (void *)hf << " pending=" << pending << " ctx=" << io_context;
    return 1;
  }
  // Teardown deferral: when the parking thread's slice-end teardown has not
  // yet swapped the saved stack back into hf->stack (parkTeardown still set),
  // the wake must not flip the frame READY here - a claimer would win
  // READY->RUNNING and enter against a stack that is still parked out (the
  // waker's READY-CAS otherwise precedes the teardown's swap in real time,
  // and the double-run guard fires on the empty stack). The flush - which
  // runs after the swap-back - owns the WAITING->READY transition and the
  // enqueue. The deferredWake store + parkTeardown re-check pairs with the
  // flush's clear-then-exchange: either the flush observes our flag (it owns
  // the wake) or we observe the cleared flag (the flush already passed -
  // fall through to the inline path, whose CAS arbitrates against the
  // flush's own transition).
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    {
      // Unwrap + publish the wake context now (the same parked-coros lock
      // discipline as the inline path below): the flush's enqueue delivers
      // this exact wait slot's completion.
      std::lock_guard<std::mutex> parkLock(parkedCorosMutex_);
      if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed) &&
          hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
        auto *entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext.load(std::memory_order_relaxed));
        delete entry;
        hf->coroNativeContextWrapped.store(false, std::memory_order_relaxed);
      }
      hf->coroNativeContext.store(io_context, std::memory_order_relaxed);
    }
    hf->deferredWake.store(true, std::memory_order_seq_cst);
    if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] unblock-deferred hf=%p id=%llu ctx=%p\n", (void *)hf,
                     (unsigned long long)hf->logCoroId, io_context);
      }
      return 1;
    }
    // The flush completed between the two loads (its exchange ran before our
    // store, so it consumed nothing): fall through to the inline path.
  }
  // Single-winner wake: claim the WAITING->READY transition. A concurrent
  // second wake (or a wake racing the slice-end state store) loses the CAS
  // here instead of double-enqueueing the frame.
  if (!hf->TryTransition(CORO_WAITING, CORO_READY)) {
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] unblock-reject(state) hf=%p id=%llu state=%d ctx=%p\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->state.load(std::memory_order_relaxed), io_context);
    }
    LOG_D << "CoroUnblock: rejected non-WAITING hf=" << (void *)hf
          << " state=" << hf->state.load(std::memory_order_relaxed);
    return 1;
  }
  {
    // Unwrap + publish under the parked-coros registry lock: WakeCorosParkedOn
    // reads (wrapped, coroNativeContext / entry->ctx) pairs under the same
    // lock to find frames parked on a module context - without the lock a
    // close-path scan could see wrapped=true against an entry this unwrap
    // just deleted and dereference freed memory. Uncontended on the wake
    // path; no lock below is ever taken while holding it.
    std::lock_guard<std::mutex> parkLock(parkedCorosMutex_);
    if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed) &&
        hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
      auto *entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext.load(std::memory_order_relaxed));
      delete entry;
      hf->coroNativeContextWrapped.store(false, std::memory_order_relaxed);
    }
    hf->coroNativeContext.store(io_context, std::memory_order_relaxed);
  }
  // Dekker-style wakeup handoff with the parking thread's teardown flush
  // (slice end clears parkTeardown, then takes deferredWake): publish the
  // deferred flag BEFORE reading parkTeardown, then consume the flag to own
  // the enqueue. The old check-then-store let a preempted waker fall into
  // the flush window: the parking thread finished its flush with an empty
  // flag and the wakeup was lost, leaving wg.wait() parked forever.
  hf->deferredWake.store(true, std::memory_order_seq_cst);
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    // The parking thread is still saving this coroutine's stack (its slice
    // end has not completed). Its teardown flush owns the enqueue; the flag
    // stays published for it to consume.
    return 0;
  }
  if (hf->isGenerator) {
    // Generators are driven step-by-step by next()/for-in on their driving
    // thread (DriveGeneratorStep pumps the event loop while the body is
    // parked on I/O). Scheduling a generator would let a worker run its
    // slices concurrently with the driver - state must flip to READY only;
    // the driver's loop picks it up on its next slice. Consume the published
    // flag so no teardown flush enqueues the generator behind the driver's
    // back.
    hf->deferredWake.store(false, std::memory_order_seq_cst);
    return 0;
  }
  if (!hf->deferredWake.exchange(false, std::memory_order_seq_cst)) {
    // The parking thread's flush consumed the flag and owns the enqueue.
    return 0;
  }
  EnqueueRunnable(hf);
  return 0;
}

// Cancellation wakeup: force a WAITING coroutine back to READY regardless of
// its pending wait context. Unlike CoroUnblock (which delivers only to a
// matching pending wait - the single wait slot must not be hijacked by a
// foreign completion), cancellation is not an I/O completion: the parked
// operation is being abandoned. The native context stays intact (exit-time
// cleanup still runs), and the abandoned operation's late completion is
// rejected by CoroUnblock's matching rule because the coroutine is no longer
// WAITING. The CancelledError is injected at the coroutine's next dispatch.
void VM::CoroForceWake(HeapFrame *hf) {
  if (hf == nullptr) {
    return;
  }
  // Claim WAITING->READY atomically: a frame that is mid-slice on another
  // thread (RUNNING), already runnable, or finished must not be resurrected
  // to READY - forcing it would let a second runner enter the live frame.
  // The cancelRequested flag set by the caller is delivered at the coroutine's
  // next dispatch regardless (slice start / blocking-call entry), so a lost
  // force here never loses the cancellation. The wake marker is set before
  // the state publish: the dispatching slice consumes it to deliver the
  // cancellation at its first instruction (the interrupted park's
  // continuation must not run - unlike a suspended frame's resume, the
  // post-park path has no defined cancelled-wake semantics).
  hf->cancelWakePending = true;
  if (!hf->TryTransition(CORO_WAITING, CORO_READY)) {
    hf->cancelWakePending = false;
    return;
  }
  // Same Dekker handoff as CoroUnblock: publish before reading parkTeardown,
  // then consume the flag to own the single enqueue.
  hf->deferredWake.store(true, std::memory_order_seq_cst);
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    // Parking thread still saving its stack; its flush owns the enqueue.
    return;
  }
  if (hf->deferredWake.exchange(false, std::memory_order_seq_cst)) {
    EnqueueRunnable(hf);
  }
}

void VM::CoroBlock(HeapFrame *hf) {
  // Null-context defense in depth: every caller derives hf from
  // E().currentCoro_, but a native path with no running slice must never
  // reach the park machinery (the derefs below would fault).
  if (hf == nullptr) {
    throw RuntimeError("cannot yield coroutine: no running coroutine context", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (E().nestedNativeDepth_ > 0) {
    // A block here would overwrite the outer native call's pending wait in
    // the coroutine's single (retryPc, coroNativeContext) slot: the outer
    // waiter's resume would re-dispatch the wrong instruction with the wrong
    // context (observed as stack underflows, faulted coroutines, and UAF on
    // freed frames). Refuse loudly instead of corrupting.
    throw RuntimeError(
      "cannot yield coroutine inside a nested native call: blocking in a callback invoked by a "
      "native function would corrupt the pending wait of the outer call",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  hf->retryPc = E().frame_->pc - 1;
  // Mark the teardown window BEFORE publishing WAITING: any CoroUnblock that
  // observes WAITING then sees parkTeardown and defers the enqueue to this
  // thread's slice end (seq_cst pairs with the CoroUnblock-side reads).
  hf->parkTeardown.store(true, std::memory_order_seq_cst);
  hf->ForceState(CORO_WAITING);
  ParkNativeCoro(hf);
  // Cancel-window re-check: a cancel landing while this coroutine was
  // RUNNING (mid-native) set cancelRequested before this park published
  // WAITING - without a re-check the flag sleeps until the parked operation
  // completes on its own (the parked wait is interrupted
  // immediately). Self-wake via the same Dekker handshake as cancel(): the
  // state flips to READY now, the teardown flush owns the single enqueue,
  // and the re-dispatched slice start delivers CancelledError through the
  // normal injection point.
  if (hf->cancelRequested.load(std::memory_order_acquire)) {
    CoroForceWake(hf);
  }
  E().coroYieldRequested_ = true;
  LOG_D << "CoroBlock: hf=" << (void *)hf << " -> WAITING (retryPc=" << (long long)hf->retryPc
        << ", readyQueue=" << (int)readyQueue_.size() << ")";
}

void VM::RegisterSyncPayload(Object *o) {
  if (o == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(syncPayloadMutex_);
  syncPayloadObjects_.push_back(o);
}

void VM::UnregisterSyncPayload(Object *o) {
  if (o == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(syncPayloadMutex_);
  for (size_t i = 0; i < syncPayloadObjects_.size(); ++i) {
    if (syncPayloadObjects_[i] == o) {
      syncPayloadObjects_.erase(syncPayloadObjects_.begin() + static_cast<ssize_t>(i));
      return;
    }
  }
}

void VM::PrepareRefcountLedgerReport() {
  // Stop the workers first: the drain's cascading destroys must not race a
  // live worker's slices (same contract as the ~VM path's shutdown call).
  MnShutdownWorkers(false);
  auto &gc = GcCollector::instance();
  // Nested structures cascade one level per drain (a drained container's
  // element destroy defers its own children), so loop until the books close.
  for (int i = 0; i < 64; ++i) {
    gc.DrainPendingDataReleases();
    if (!gc.HasPendingDataReleases()) {
      break;
    }
  }
}

void VM::ParkNativeCoro(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  // Dedup: the same frame parks again on every native wait call, and each
  // push would leave a duplicate entry here until it completes. The exit-time
  // prune erases duplicates one-by-one (quadratic memmove), so repeated waits
  // (a read loop over a dead peer) made shutdown burn a core for minutes.
  // The pin below is pushed once per LIST ENTRY, not once per park call.
  if (hf->nativeParked) {
    return;
  }
  // Pin while parked: the wait may never complete (e.g. a background server),
  // and without a root the mark-sweep would free the frame mid-wait.
  GcRef(reinterpret_cast<GcHeader *>(hf));
  hf->nativeParked = true;
  nativeParkedCoros_.push_back(hf);
}

void VM::PruneParkedNativeCoros() {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  for (size_t i = 0; i < nativeParkedCoros_.size();) {
    HeapFrame *hf = nativeParkedCoros_[i];
    // Abandoned parks keep their pin on purpose: the module's late
    // completion still holds the raw frame pointer and must find the frame
    // alive (CoroUnblock's reject path consumes the marker).
    if (hf->state == CORO_DONE && !hf->nativeParkAbandoned) {
      hf->nativeParked = false;
      nativeParkedCoros_.erase(nativeParkedCoros_.begin() + static_cast<ssize_t>(i));
      GcUnref(reinterpret_cast<GcHeader *>(hf));
      continue;
    }
    ++i;
  }
}

// Drop an abandoned park's registry pin: called when the module's late
// completion finally arrives for a finished frame (CoroUnblock's reject
// path). The frame is DONE and never re-arms its wait, so the wake itself
// is rejected - only the pin is consumed.
void VM::ReleaseAbandonedPark(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  if (!hf->nativeParkAbandoned) {
    return;
  }
  hf->nativeParkAbandoned = false;
  hf->nativeParked = false;
  nativeParkedCoros_.erase(std::remove(nativeParkedCoros_.begin(), nativeParkedCoros_.end(), hf),
                           nativeParkedCoros_.end());
  GcUnref(reinterpret_cast<GcHeader *>(hf));
}

void VM::WakeCorosParkedOn(void *ioContext) {
  // Context-keyed wake for module close paths (socket close vs a parked
  // recv): the module holds its own context, not a coroutine frame, and a
  // frame pointer cached in module memory carries no lifetime guarantee once
  // the parked coroutine has resumed and completed - a concurrent sweep may
  // free it mid-deref. Every frame in nativeParkedCoros_ is pinned (GcRef at
  // registration, dropped at prune), so matching under the registry lock and
  // holding an extra pin across the wake is safe by construction. The
  // pending-wait match (CoroUnblock's pending == ioContext rule) arbitrates:
  // frames parked on a different context, already woken, or finished are
  // rejected harmlessly.
  if (ioContext == nullptr) {
    return;
  }
  std::vector<HeapFrame *> matches;
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      // Acquire pairs with the release publish in the blocking-with-cleanup
      // module API: no lock edge orders this read against the park that
      // installed the entry.
      void *pending = hf->coroNativeContext.load(std::memory_order_acquire);
      if (pending != nullptr && hf->coroNativeContextWrapped.load(std::memory_order_relaxed)) {
        pending = static_cast<CoroNativeContextEntry *>(pending)->ctx;
      }
      if (pending == ioContext) {
        GcRef(reinterpret_cast<GcHeader *>(hf));
        matches.push_back(hf);
      }
    }
  }
  for (auto *hf : matches) {
    CoroUnblock(hf, ioContext);
    GcUnref(reinterpret_cast<GcHeader *>(hf));
  }
}

void VM::ConsumeAbandonedNativePark(HeapFrame *hf) {
  // Cancel-time consumption of a parked native call's context entry. The
  // cancel injection throws before the parked instruction re-dispatches, so
  // nothing else will ever consume the entry: left attached, a later native
  // call in the same coroutine received the entry pointer as its
  // resumeContext (type confusion against the module's context struct - the
  // module then freed it with the wrong deallocator or read out of bounds).
  // The registry lock pairs with CoroUnblock's unwrap: a wake can never be
  // mid-unwrap here (the frame is RUNNING, claimed by this slice), but the
  // lock keeps the field dance consistent with WakeCorosParkedOn's reads.
  if (hf == nullptr) {
    return;
  }
  CoroNativeContextEntry *entry = nullptr;
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed) &&
        hf->coroNativeContext.load(std::memory_order_acquire) != nullptr) {
      // Acquire pairs with the release publish: the entry's function pointers
      // are read after this block, outside the registry lock.
      entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext.load(std::memory_order_acquire));
      hf->coroNativeContext.store(nullptr, std::memory_order_relaxed);
      hf->coroNativeContextWrapped.store(false, std::memory_order_relaxed);
    } else if (hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
      // A delivered-but-not-yet-re-dispatched wake (the cancel raced the
      // completion): the wake already unwrapped the entry, so the raw
      // context's releaser was the would-be resume. Drop the pointer - the
      // module's own completion bookkeeping owns it in this narrow window.
      hf->coroNativeContext.store(nullptr, std::memory_order_relaxed);
    } else {
      // Internal park (channel / wg / mutex / stdin / timer): no native
      // context entry to consume.
      return;
    }
  }
  hf->coroResumingNative = false;
  if (entry == nullptr) {
    return;
  }
  // The module's late completion still holds the raw frame pointer (an
  // abandon hook can cancel wake sources it controls, but a detached
  // resolver/connect thread cannot be revoked): keep the registry pin until
  // that completion arrives - CoroUnblock's reject path consumes the marker.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    hf->nativeParkAbandoned = true;
  }
  if (entry->abandon != nullptr) {
    // The module can release mid-run: cancel its wake sources and drop its
    // park reference now (must not throw; runs on this runner thread).
    LangParkInfo info{};
    info.structSize = sizeof(LangParkInfo);
    info.ctx = entry->ctx;
    info.reason = LANG_PARK_RELEASE_CANCEL;
    entry->abandon(entry->ownerApi, &info);
    delete entry;
    return;
  }
  // The module cannot safely release mid-run (background completions may
  // still hold the context): keep it alive and defer the cleanup to
  // shutdown alongside the frame walk.
  {
    std::lock_guard<std::mutex> lock(abandonedParksMutex_);
    abandonedParks_.push_back(entry);
  }
}

}  // namespace vm
}  // namespace lang
