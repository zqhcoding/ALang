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

// Coroutine observation: fault rethrow, handle resolution, the
// waitAll/waitAny intrinsics with the multi-target result wait,
// coroutine method dispatch and the drive loop, extracted
// verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "vm/core/coro/coro_internal.h"
#include "vm/native_wait.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <vector>

namespace lang {
namespace vm {

namespace {
// Identity-based removal from readyQueue_ for the index-driven cleanup loops.
// FinishCoro's wake path enqueues result waiters at the end of the queue, and
// a nested drive inside a slice can pop entries, so the loop's index may point
// past a shifted or shrunk queue: a swap-assign would clobber the entry that
// moved into ri (container-overflow under ASan when the index landed past a
// shrunk size; a silently lost pop in release). Erasing by identity keeps the
// scan correct - the replacement element shifts into ri, matching the
// swap-remove traversal - and a frame whose entry a nested cleanup already
// took is simply not found.
void EraseReadyQueueEntry(std::vector<HeapFrame *> &queue, HeapFrame *hf) {
  auto it = std::find(queue.begin(), queue.end(), hf);
  if (it != queue.end()) {
    queue.erase(it);
  }
}
}  // namespace

// Starvation guard (RunAndBlock): minimum spacing between non-blocking stdin
// polls while coroutine activity is continuous and a reader waits. Generous
// enough that normal workloads never hit it more than a few times per second.
namespace {
constexpr uint64_t kStarvedStdinPollIntervalMs = 50;
constexpr uint64_t kStarvedStdoutPollIntervalMs = 20;
}  // namespace

// Worker-context waitAny park state: the observer is registered in every
// unfinished target's resultWaiters and parked via MnParkForResult; the
// deadline timer force-wakes it (a null-context CoroUnblock would be
// rejected as a foreign wait - the same reasoning behind FinishCoro's
// direct result-waiter wake). The
// target list mirrors the registrations the park made: a teardown from
// FinishCoro or the cancel injection must remove them, because a surviving
// entry dangles once the observer's frame is freed (the completing target's
// wake would then touch reclaimed memory).
struct WaitAnyParkState {
  VM *vm;
  HeapFrame *hf;
  void *timer;
  bool timed{false};
  std::chrono::steady_clock::time_point deadline{};
  std::vector<HeapFrame *> targets;
  std::mutex mu;
  bool dead{false};
};

static void WaitAnyTimerCb(void *ctx, int, uint32_t) {
  auto *st = static_cast<WaitAnyParkState *>(ctx);
  VM *vm = nullptr;
  HeapFrame *hf = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    if (st->dead) {
      return;
    }
    vm = st->vm;
    hf = st->hf;
  }
  // CoroForceWake bypasses context matching (the park is a result wait with
  // no native context of its own): the re-dispatched waitAny/waitAll
  // recovers the deadline from the park state, re-scans its targets, and
  // throws TimeoutError when the deadline passed. Do NOT StopEventLoop (a
  // lingering stop flag halts timer dispatches for the whole VM - same
  // contract as the wg timer).
  if (vm != nullptr && hf != nullptr) {
    vm->CoroForceWake(hf);
  }
}

void VM::WaitAnyParkTeardown(HeapFrame *hf) {
  if (hf == nullptr || hf->waitAnyState == nullptr) {
    return;
  }
  auto *st = static_cast<WaitAnyParkState *>(hf->waitAnyState);
  hf->waitAnyState = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    st->dead = true;
  }
  if (st->timer != nullptr && eventLoop_ != nullptr) {
    LangEventLoopDelTimer(eventLoop_, st->timer);
  }
  // Remove every registration this park made: the frame is dying (DONE
  // bookkeeping or cancel injection), so a surviving waiter entry would
  // outlive the frame it points at. The single-worker runtime registers
  // without the scheduler lock (single-threaded heap) - deregister the
  // same way or the stale entry dangles there too.
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    for (auto *target : st->targets) {
      auto &w = target->resultWaiters;
      w.erase(std::remove(w.begin(), w.end(), hf), w.end());
    }
  } else {
    for (auto *target : st->targets) {
      auto &w = target->resultWaiters;
      w.erase(std::remove(w.begin(), w.end(), hf), w.end());
    }
  }
  delete st;
}

void VM::ThrowCoroFault(HeapFrame *hf) {
  // Observing a faulted coroutine delivers it to the observer. The
  // unobserved-fault accounting is closed exactly once per fault through
  // the frame's atomic state word: the observation either consumes a mark
  // the completion path already made (1 -> 2, counter decremented) or
  // claims the fault before any mark (0 -> 2, counter never incremented
  // and the later mark attempt loses its CAS). Repeat observations see
  // state 2 and never drive the counter negative - either drift could
  // suppress the exit-fatal for a later genuinely-unobserved fault.
  if (hf->faulted) {
    uint8_t st = hf->faultUnobservedState.load(std::memory_order_acquire);
    while (st != 2) {
      if (hf->faultUnobservedState.compare_exchange_weak(st, 2, std::memory_order_acq_rel, std::memory_order_acquire)) {
        if (st == 1) {
          int prev = unobservedFaultCount_.fetch_sub(1, std::memory_order_acq_rel);
          if (prev <= 1) {
            unobservedFault_.store(false, std::memory_order_release);
          }
        }
        break;
      }
    }
  }
  // Delivery latch: this fault has now reached an observer, so the unified
  // DONE bookkeeping must never (re)count it as unobserved - the CAS above
  // settled the state word, and a later FinishCoro re-marking the same
  // frame would resurrect the deferred fatal after a caught fault.
  if (hf->faulted) {
    hf->faultExemptUnobserved.store(true, std::memory_order_release);
  }
  // Cross-thread observers rethrow with the THROWER's recorded position: the
  // observer's own GetCurrentXxx() would blame the observation site instead
  // of the original throw point (error_lineno contract).
  const std::string &file = !hf->faultFilename.empty() ? hf->faultFilename : GetCurrentFileName();
  ssize_t line = hf->faultLineno != 0 ? hf->faultLineno : GetCurrentLineno();
  int colStart = hf->faultColStart != 0 ? hf->faultColStart : GetCurrentColStart();
  int colLen = hf->faultColLen;
  RuntimeError rethrow(hf->faultMessage, file, line, colStart, colLen);
  if (!hf->faultClassName.empty()) {
    rethrow.setClassName(hf->faultClassName);
  }
  // Preserve the typed extension attributes (SystemExit .code, socket
  // .errno, ...). Two record shapes exist: raw typed throws carry their
  // attrs in the frame's faultExtAttrs (persisted at slice-end; the value
  // slot stays Void), while slot-carrying throws keep them in the stored
  // ExceptionInfo - rebuild from whichever is present, exactly like the
  // generator fault delivery, so the observer can inspect them and a
  // rethrow reaching the top level exits with the requested code.
  if (hf->result.Type() == SlotException && hf->result.GetException() != nullptr) {
    for (const auto &attr : hf->result.GetException()->extAttrs) {
      rethrow.setExtAttr(attr.first, attr.second);
    }
  }
  for (const auto &attr : hf->faultExtAttrs) {
    rethrow.setExtAttr(attr.first, attr.second);
  }
  // Chain marker: only exempt (wait-cycle) faults carry the exemption
  // through the observation chain; normal faults keep their accounting.
  rethrow.setCoroFaultRedelivery(hf->faultExemptUnobserved.load(std::memory_order_acquire));
  // The observer's handler search must report the FAULTING coroutine's call
  // chain, not the observation site's: stamp the frames captured at the
  // fault record so the search reuses them instead of capturing fresh ones.
  if (hf->faultStack.frameCount != 0) {
    rethrow.setCapturedFrames(hf->faultStack);
  }
  throw rethrow;
}

HeapFrame *VM::CoroHandleFromSlot(const Slot &slot) {
  if (slot.Tag() != Slot::kTagCoro || slot.GetPtr() == nullptr) {
    return nullptr;
  }
  return static_cast<HeapFrame *>(slot.GetPtr());
}

bool VM::ParseWaitTimeout(const SlotArgsView &args, std::chrono::steady_clock::time_point *outDeadline) {
  if (args.size() < 2) {
    return false;
  }
  const Slot &msSlot = args[args.size() - 1];
  if (!msSlot.IsInt()) {
    throw TypeError("timeout must be an int number of milliseconds", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const int64_t ms = msSlot.GetInt();
  if (ms < 0) {
    throw ValueError("timeout must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
  }
  *outDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  return true;
}

Slot VM::IntrinsicWaitAll(const SlotArgsView &args) {
  if (args.size() < 1 || args.size() > 2) {
    throw TypeError("waitAll(list[, timeoutMs]) requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const Slot &listSlot = args[0];
  if (!listSlot.IsObject() || listSlot.GetObject()->listData == nullptr) {
    throw TypeError("waitAll requires a list of coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  List *arr = listSlot.GetObject()->listData;
  // Pure-int lists store their elements in intElements with an empty
  // elements vector: without the flush the handle-validation loop below
  // never runs and int lists silently pass as empty handle lists
  // (waitAll returned [], waitAny misreported "requires a non-empty list").
  arr->FlushIntElements();
  std::vector<HeapFrame *> targets;
  targets.reserve(arr->elements.size());
  for (const auto &elem : arr->elements) {
    HeapFrame *hf = CoroHandleFromSlot(elem);
    if (hf == nullptr) {
      throw TypeError("waitAll list elements must be coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    targets.push_back(hf);
  }
  std::chrono::steady_clock::time_point deadline{};
  const bool hasDeadline = ParseWaitTimeout(args, &deadline);
  HeapFrame *selfCoro = E().currentCoro_;
  // Waiting on the running coroutine itself can never complete - reject
  // instead of pumping (or parking on) an unfinishable target forever.
  for (auto *hf : targets) {
    if (hf == selfCoro) {
      throw RuntimeError("waitAll target is the running coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Any non-main caller parks (same split as waitAny): the blocking drive
  // below would run inside the caller's slice, keeping the frame RUNNING -
  // un-observable by .wait in the single-worker runtime (false wait-cycle
  // refusal) - and touching the coordinator-only queues in the parallel
  // runtime.
  if (selfCoro != nullptr && selfCoro != mainCoro_) {
    return MultiTargetWorkerWait(MultiWaitMode::kAll, targets, hasDeadline ? &deadline : nullptr);
  }
  Object *resultObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(resultObj));
  GcCollector::TempRootGuard resultObjGuard2(reinterpret_cast<GcHeader *>(resultObj));
  resultObj->className = "list";
  resultObj->classCodeIndex = 0;
  List *resultList = GcNew<List>();
  resultObj->SetListData(resultList);
  resultList->intMode = false;
  for (HeapFrame *hf : targets) {
    if (hf->state != CORO_DONE) {
      // Runs the scheduler (and the event loop) until this target completes.
      // A deadline expiry throws TimeoutError; a faulted target rethrows its
      // catchable fault (idempotent, same as .result). The waited
      // coroutines are never cancelled by a timeout.
      RunCoroUntilDone(hf, hasDeadline ? &deadline : nullptr);
    } else {
      // DONE fast path (or the re-dispatch after our park was woken): the
      // earlier MnWaitForResult registration's pin must go.
      ReleaseResultPin(E().currentCoro_, hf);
    }
    if (hf->faulted) {
      GcUnref(reinterpret_cast<GcHeader *>(resultObj));
      ThrowCoroFault(hf);
    }
    resultList->elements.push_back(hf->result);
  }
  Slot result = Slot::MakeObject(resultObj);
  GcUnref(reinterpret_cast<GcHeader *>(resultObj));
  return result;
}

Slot VM::MultiTargetWorkerWait(MultiWaitMode mode, const std::vector<HeapFrame *> &targets,
                               const std::chrono::steady_clock::time_point *deadline) {
  const bool isAny = (mode == MultiWaitMode::kAny);
  HeapFrame *self = E().currentCoro_;
  std::chrono::steady_clock::time_point deadlineLocal{};
  bool hasDeadline = deadline != nullptr;
  if (hasDeadline) {
    deadlineLocal = *deadline;
  }
  // Deregister this observer from every target (one lock acquisition; the
  // single-worker runtime has no scheduler mutex - heap mutations are
  // single-threaded there).
  auto deregisterAll = [&]() {
    if (sched_ != nullptr) {
      std::lock_guard<std::mutex> lock(sched_->mu_);
      for (auto *hf : targets) {
        auto &w = hf->resultWaiters;
        w.erase(std::remove(w.begin(), w.end(), self), w.end());
      }
    } else {
      for (auto *hf : targets) {
        auto &w = hf->resultWaiters;
        w.erase(std::remove(w.begin(), w.end(), self), w.end());
      }
    }
  };
  // Dispose the park state at every exit path (return, timeout, fault
  // rethrow). The state must NOT die on the CoroParkedSignal unwind - it is
  // handed to the frame for the park and recovered at the next entry.
  auto disposeState = [&]() {
    if (self->waitAnyState == nullptr) {
      return;
    }
    auto *st = static_cast<WaitAnyParkState *>(self->waitAnyState);
    self->waitAnyState = nullptr;
    void *timer = nullptr;
    {
      std::lock_guard<std::mutex> lock(st->mu);
      st->dead = true;
      timer = st->timer;
      st->timer = nullptr;
    }
    if (timer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, timer);
    }
    delete st;
  };
  // Park-state recovery/creation. The state lives for the WHOLE call
  // (created before the first registration): the cancel injection and the
  // DONE bookkeeping tear it down even when the frame dies mid-loop
  // unparked, so no waiter entry outlives the frame. A resume of a parked
  // wait recovers the ORIGINAL deadline - the re-dispatched intrinsic
  // re-parsed the literal args into a fresh now+ms, and parking on that
  // would restart the timer forever (never expiring; same contract as the
  // wg timed wait). Registrations stay in place across the recovery:
  // dropping them before the re-scan would open a window where a faulting
  // target is accounted unobserved even though this observer was about to
  // observe it.
  if (self->waitAnyState != nullptr) {
    auto *st0 = static_cast<WaitAnyParkState *>(self->waitAnyState);
    void *oldTimer = nullptr;
    {
      std::lock_guard<std::mutex> lock(st0->mu);
      hasDeadline = st0->timed;
      deadlineLocal = st0->deadline;
      oldTimer = st0->timer;
      st0->timer = nullptr;
    }
    if (oldTimer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, oldTimer);
    }
  } else {
    auto *st = new WaitAnyParkState{this, self, nullptr, hasDeadline, deadlineLocal, targets, {}, false};
    self->waitAnyState = st;
  }
  for (;;) {
    MnEnterSafepointIfRequested();
    if (isAny) {
      // Completed-target scan (registration order decides ties: the first
      // completed target in argument order wins).
      for (size_t i = 0; i < targets.size(); ++i) {
        if (targets[i]->state == CORO_DONE) {
          deregisterAll();
          disposeState();
          return Slot::Int(static_cast<int64_t>(i));
        }
      }
    } else {
      // Sequential-contract scan: the original blocking drive completed
      // targets in argument order and rechecked each one's fault before
      // driving the next. The prefix scan mirrors that: the first DONE
      // target that faulted (with every predecessor completed) rethrows;
      // a not-yet-DONE target gates its successors' faults exactly like
      // the sequential drive.
      size_t donePrefix = 0;
      for (; donePrefix < targets.size(); ++donePrefix) {
        HeapFrame *hf = targets[donePrefix];
        if (hf->state != CORO_DONE) {
          break;
        }
        if (hf->faulted) {
          deregisterAll();
          disposeState();
          ThrowCoroFault(hf);
          return Slot::Void();
        }
      }
      if (donePrefix == targets.size()) {
        deregisterAll();
        disposeState();
        // Results in argument order (same tail as the main-path waitAll).
        Object *resultObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(resultObj));
        GcCollector::TempRootGuard resultObjGuard(reinterpret_cast<GcHeader *>(resultObj));
        resultObj->className = "list";
        resultObj->classCodeIndex = 0;
        List *resultList = GcNew<List>();
        resultObj->SetListData(resultList);
        resultList->intMode = false;
        for (HeapFrame *hf : targets) {
          resultList->elements.push_back(hf->result);
        }
        Slot result = Slot::MakeObject(resultObj);
        GcUnref(reinterpret_cast<GcHeader *>(resultObj));
        return result;
      }
    }
    if (hasDeadline && std::chrono::steady_clock::now() >= deadlineLocal) {
      deregisterAll();
      disposeState();
      throw TimeoutError(isAny ? "waitAny timed out" : "waitAll timed out", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    // Registration refresh: remove + re-add under one lock so the
    // registration is continuous across iterations. A target completing
    // right after the unlock sees a registered waiter (no unobserved-fault
    // accounting) and its completion is caught by the next loop's scan.
    {
      if (sched_ != nullptr) {
        std::lock_guard<std::mutex> lock(sched_->mu_);
        for (auto *hf : targets) {
          auto &w = hf->resultWaiters;
          w.erase(std::remove(w.begin(), w.end(), self), w.end());
          if (hf->state != CORO_DONE) {
            w.push_back(self);
          }
        }
      } else {
        for (auto *hf : targets) {
          auto &w = hf->resultWaiters;
          w.erase(std::remove(w.begin(), w.end(), self), w.end());
          if (hf->state != CORO_DONE) {
            w.push_back(self);
          }
        }
      }
    }
    // Assist-pull (parallel runtime only): give runnable targets one slice
    // on this worker so a target no popper picks up still progresses. In
    // the single-worker runtime the observer PARKS instead - the rotation
    // (main's readyQueue_ round-robin) drives the targets. A fault in the
    // assisted slice is contained on the handle (ambient drive markers -
    // the observer reads it at .result, the waitAny contract); re-enqueue
    // an unqueued suspended target after the slice or it strands with no
    // runner.
    for (size_t i = 0; mnParallel_ && i < targets.size(); ++i) {
      HeapFrame *hf = targets[i];
      if (hf->state != CORO_READY && hf->state != CORO_SUSPENDED) {
        continue;
      }
      if (MnPullIfQueued(hf) || (hf->state == CORO_SUSPENDED && MnCoroUnqueued(hf))) {
        RunCoroSlice(hf, StressSliceSize());
        if (hf->state == CORO_DONE) {
          FinishCoro(hf);
        } else if (hf->state == CORO_SUSPENDED && MnCoroUnqueued(hf)) {
          EnqueueRunnable(hf);
        }
      }
    }
    bool progressed = false;
    if (isAny) {
      for (auto *hf : targets) {
        if (hf->state == CORO_DONE) {
          progressed = true;
          break;
        }
      }
    } else {
      progressed = true;
      for (auto *hf : targets) {
        if (hf->state != CORO_DONE) {
          progressed = false;
          break;
        }
      }
    }
    if (progressed) {
      continue;
    }
    // Arm the deadline timer BEFORE the park: the wake may arrive the
    // instant WAITING publishes, and a timer armed after a missed wake
    // would strand the waiter. Expiry is an exact sub-millisecond test -
    // truncating the remainder to whole milliseconds threw a spurious
    // timeout while up to 999us of the caller's budget remained. The timer
    // delay rounds UP to a whole millisecond (min 1): it must never fire
    // before the deadline, and the re-dispatched wait re-checks the
    // deadline exactly, so an overshoot converges on the timeout throw.
    if (hasDeadline && eventLoop_ != nullptr) {
      const auto remaining = deadlineLocal - std::chrono::steady_clock::now();
      if (remaining <= std::chrono::steady_clock::duration::zero()) {
        deregisterAll();
        disposeState();
        throw TimeoutError(isAny ? "waitAny timed out" : "waitAll timed out", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
      }
      const auto remainUs = std::chrono::duration_cast<std::chrono::microseconds>(remaining).count();
      const auto delayMs = std::max<int64_t>((remainUs + 999) / 1000, 1);
      auto *st = static_cast<WaitAnyParkState *>(self->waitAnyState);
      st->timer = LangEventLoopAddTimer(eventLoop_, static_cast<uint32_t>(delayMs), WaitAnyTimerCb, st);
    }
    MnParkForResult(self);
  }
}

Slot VM::IntrinsicWaitAny(const SlotArgsView &args) {
  if (args.size() < 1 || args.size() > 2) {
    throw TypeError("waitAny(list[, timeoutMs]) requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const Slot &listSlot = args[0];
  if (!listSlot.IsObject() || listSlot.GetObject()->listData == nullptr) {
    throw TypeError("waitAny requires a list of coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  List *arr = listSlot.GetObject()->listData;
  // Same intMode blindness as waitAll: flush so pure-int lists reach the
  // handle validation instead of degrading to an empty target list.
  arr->FlushIntElements();
  std::vector<HeapFrame *> targets;
  targets.reserve(arr->elements.size());
  for (const auto &elem : arr->elements) {
    HeapFrame *hf = CoroHandleFromSlot(elem);
    if (hf == nullptr) {
      throw TypeError("waitAny list elements must be coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    targets.push_back(hf);
  }
  if (targets.empty()) {
    throw ValueError("waitAny requires a non-empty list", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  std::chrono::steady_clock::time_point deadline{};
  const bool hasDeadline = ParseWaitTimeout(args, &deadline);
  HeapFrame *selfCoro = E().currentCoro_;
  // Waiting on the running coroutine itself can never complete - reject
  // instead of pumping siblings forever and reporting a generic deadlock.
  for (auto *hf : targets) {
    if (hf == selfCoro) {
      throw RuntimeError("waitAny target is the running coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Any non-main caller parks: the pump below blocks the caller's slice
  // inside a native frame, which makes the observer un-observable (a
  // concurrent .wait on it hits the running-frame refusal) and, in the
  // parallel runtime, races the coordinator-only readyQueue_. The park is
  // the same multi-target result-wait for both runtimes - the single-worker
  // rotation drives the targets and their completion wakes the observer.
  if (selfCoro != nullptr && selfCoro != mainCoro_) {
    return MultiTargetWorkerWait(MultiWaitMode::kAny, targets, hasDeadline ? &deadline : nullptr);
  }
  for (;;) {
    if (mnParallel_) {
      MnEnterSafepointIfRequested();
    }
    if (fatalPanicPending_.load(std::memory_order_acquire)) {
      // A worker hit an unrecovered panic: no further user code
      // may run - tear down and exit here (only the coordinator may).
      RunFatalPanicExit();
    }
    DrainPendingWakes();
    // Registration order decides ties: the first completed target wins.
    for (size_t i = 0; i < targets.size(); ++i) {
      if (targets[i]->state == CORO_DONE) {
        return Slot::Int(static_cast<int64_t>(i));
      }
    }
    bool anyWaiting = false;
    for (HeapFrame *hf : targets) {
      if (hf->state == CORO_WAITING) {
        anyWaiting = true;
        break;
      }
    }
    bool pumped = false;
    const int64_t nowMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
    for (size_t ri = 0; ri < readyQueue_.size();) {
      HeapFrame *other = readyQueue_[ri];
      if (other == selfCoro) {
        ++ri;
        continue;
      }
      if (other->state == CORO_DONE) {
        // Unified DONE bookkeeping (FinishCoro is idempotent - a frame the
        // worker pop path already finished is a no-op here), then drop the
        // stale queue entry.
        FinishCoro(other);
        EraseReadyQueueEntry(readyQueue_, other);
        continue;
      }
      // A mid-park-teardown frame (stack still live in the parking
      // thread's executor, a waker may already have flipped it READY) is
      // not dispatchable by state: the in-slice claim would succeed
      // against the woken state and enter with an empty stack. A WAITED
      // target is always driven (same contract as RunCoroUntilDone driving
      // its target - the observer explicitly waits on it, the yield-park
      // freeze would deadlock the very wait that holds the handle);
      // bystander frames respect the rotation freeze with the
      // same valve and blocked-target lift as the round-robin pump.
      bool isTarget = false;
      for (auto *hf : targets) {
        if (hf == other) {
          isTarget = true;
          break;
        }
      }
      bool dispatchable = other->state == CORO_READY && !other->parkTeardown.load(std::memory_order_seq_cst);
      if (!dispatchable && other->state == CORO_SUSPENDED) {
        // A requested cancellation lifts the yield-park freeze: the
        // suspended observation it protects is moot once the user cancels,
        // and the SPEC bounds the cancel delivery by one slice.
        dispatchable = isTarget || !other->yieldParked || anyWaiting ||
                       other->refcount.load(std::memory_order_acquire) == 1 ||
                       other->cancelRequested.load(std::memory_order_acquire) ||
                       nowMs - other->yieldParkedAtMs >= kYieldParkFreezeMs;
      }
      if (dispatchable) {
        RunCoroSlice(other, StressSliceSize());
        pumped = true;
      }
      ++ri;
    }
    // Real progress marker for the sysmon's quiescent-pump check: a round
    // that ran sibling slices must reset the streak (the heartbeat alone is
    // re-fed by the blocking pump's kick cycle without any coroutine having
    // run).
    if (pumped && sysmonActive_) {
      sysmon_.NoteProgress();
    }
    if (anyWaiting) {
      if (eventLoop_ != nullptr) {
        LangEventLoopProcessPosts(eventLoop_);
        LangEventLoopFireExpiredTimers(eventLoop_);
        pumped = true;
      }
    }
    if (hasDeadline && std::chrono::steady_clock::now() >= deadline) {
      throw TimeoutError("waitAny timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    if (!pumped) {
      // No runnable sibling and nothing to pump: the remaining targets can
      // only be waiting on I/O that nothing drives (or the caller spun from
      // the main coroutine with no siblings at all). Waiting targets still
      // have pending I/O driven by their own parked slices - if nothing is
      // runnable and nothing is waiting on driven I/O, this is a deadlock -
      // except in the parallel runtime, where alive targets progress on
      // worker threads: block on the event loop with a bounded kick timer
      // (mirror the RunCoroUntilDone main branch) and re-scan on every
      // kick, instead of spinning a 2ms cv wait that also delays GC
      // safepoint arrival (main never enters the barrier from here).
      bool anyAlive = false;
      for (HeapFrame *hf : targets) {
        if (hf->state != CORO_DONE) {
          anyAlive = true;
          break;
        }
      }
      if (anyAlive && !anyWaiting) {
        if (mnParallel_ && sched_ != nullptr) {
          if (eventLoop_ != nullptr) {
            // Quiescent-pump tracking (sysmon watchdog): evaluated BEFORE
            // any kick/deadline timer is armed - those are poll timers, not
            // real wakeups. This path runs only when nothing was pumped
            // this round, so quiescence is just the nothing-armed check.
            sysmon_.PumpEntry(!lang::HasWatchers(eventLoop_));
            void *deadlineTimer = nullptr;
            // Parallel runtime: worker-side progress must be re-checked at
            // bounded latency even with a deadline armed - the kick timer
            // stops the loop so the loop top re-scans.
            void *parallelKickTimer = LangEventLoopAddTimer(
              eventLoop_, 25,
              [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
            if (hasDeadline) {
              auto remainingMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now())
                  .count();
              if (remainingMs > 0) {
                deadlineTimer = LangEventLoopAddTimer(
                  eventLoop_, static_cast<uint32_t>(std::max<int64_t>(remainingMs, 1)),
                  [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); },
                  eventLoop_);
              }
            }
            // Block only when a wakeup is guaranteed (the kick timer armed;
            // an AddTimer failure would otherwise wedge the wait with no
            // wakeup at all - same guard as the RunCoroUntilDone pump).
            if (deadlineTimer != nullptr || parallelKickTimer != nullptr) {
              lang::RunEventLoop(eventLoop_);
            }
            sysmon_.PumpExit();
            if (deadlineTimer != nullptr) {
              LangEventLoopDelTimer(eventLoop_, deadlineTimer);
            }
            if (parallelKickTimer != nullptr) {
              LangEventLoopDelTimer(eventLoop_, parallelKickTimer);
            }
            // Recovery sweep: drain completions that landed while the loop
            // was exiting (same contract as the RunCoroUntilDone pump).
            LangEventLoopProcessPosts(eventLoop_);
            LangEventLoopFireExpiredTimers(eventLoop_);
          } else {
            std::unique_lock<std::mutex> lock(sched_->mu_);
            sched_->cv_.wait_for(lock, std::chrono::milliseconds(2),
                                 [this] { return !sched_->AllQueuesEmpty() || sched_->gcRequested_; });
          }
          continue;
        }
        throw RuntimeError("waitAny deadlock: no runnable coroutine can complete the targets", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
  }
}

Slot VM::HandleCoroMethod(HeapFrame *hf, const std::string &method, const SlotArgsView &args) {
  if (method == "cancel") {
    if (!args.empty()) {
      throw TypeError("cancel() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    if (hf->state == CORO_DONE) {
      return Slot::Bool(false);
    }
    hf->cancelDeferred.store(false, std::memory_order_release);
    hf->cancelRequested.store(true, std::memory_order_release);
    if (hf->state == CORO_WAITING) {
      // Force-wake: cancellation is not an I/O completion, so the wakeup
      // must bypass CoroUnblock's matching-pending-wait contract (a
      // cleanup-parked wait - e.g. sleep - would reject a null-context
      // wakeup and the cancellation would never be delivered).
      CoroForceWake(hf);
    }
    return Slot::Bool(true);
  }
  if (method != "wait") {
    throw AttributeError("coroutine has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }
  if (args.size() > 1) {
    throw TypeError("wait([timeoutMs]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  std::chrono::steady_clock::time_point deadline{};
  bool hasDeadline = false;
  if (args.size() == 1) {
    const Slot &msSlot = args[0];
    if (!msSlot.IsInt()) {
      throw TypeError("timeout must be an int number of milliseconds", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const int64_t ms = msSlot.GetInt();
    if (ms < 0) {
      throw ValueError("timeout must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    hasDeadline = true;
  }
  Slot result;
  if (hf->state != CORO_DONE) {
    // Bounded .result: drives the scheduler (and event loop) until this
    // coroutine completes or the deadline passes. On timeout the coroutine
    // keeps running in the queue; a later .result/wait still works.
    RunCoroUntilDone(hf, hasDeadline ? &deadline : nullptr);
  } else {
    // DONE fast path (or the re-dispatch after our park was woken by the
    // completion): release the observer pin the earlier MnWaitForResult
    // registration took - RunCoroUntilDone's own exit paths never ran.
    ReleaseResultPin(E().currentCoro_, hf);
  }
  if (hf->faulted) {
    ThrowCoroFault(hf);
  }
  result = hf->result;
  return result;
}

Slot VM::RunCoroUntilDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline) {
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] rud enter hf=%p state=%d par=%d\n", (void *)hf, (int)hf->state, (int)mnParallel_);
  }
  // The drive target is polled raw across the whole loop (state reads, slice
  // runs, result capture). A nested drive's DONE cleanup (FinishCoro) releases
  // the queue's ownership ref and can free the frame while an OUTER drive on
  // this same thread still polls it: each observer of a nested-observer chain
  // runs inside the previous one's drive, so observer N's round-robin can
  // FinishCoro the very frame observer N-1 is mid-poll on. The observer pin
  // (resultPinFor) does not exist on paths that fault before registering
  // (the wait-chain depth error) or for a null currentCoro_. Hold one strong
  // reference for the duration of the drive so the last FinishCoro unref
  // lands on rc >= 1 and the frame is freed only after every poller exits.
  struct DriveTargetRef {
    HeapFrame *hf;
    explicit DriveTargetRef(HeapFrame *h) : hf(h) {
      if (hf != nullptr) {
        GcRef(reinterpret_cast<GcHeader *>(hf));
      }
    }
    ~DriveTargetRef() {
      if (hf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(hf));
      }
    }
  } driveTargetRef(hf);
  if (hf->state == CORO_DONE) {
    // Acquire-side fence: order the worker's result writes before the read.
    while (!MnIsDone(hf)) {
      std::this_thread::yield();
    }
    // Parallel runtime: the observer resumes mid-slice (its module-root vars
    // copy was refreshed only at the last slice start), so pull the current
    // attribute values before it reads globals after this wait.
    if (mnParallel_ && E().currentCoro_ != nullptr) {
      SyncModuleRootFromAttrs(E().currentCoro_, "until-done-early", true);
    }
    // Same idempotent-rethrow rule as the .result attribute path: a faulted
    // coroutine never yields its raw stored exception value as a result.
    if (hf->faulted) {
      ReleaseResultPin(E().currentCoro_, hf);
      ThrowCoroFault(hf);
    }
    ReleaseResultPin(E().currentCoro_, hf);
    return hf->result;
  }
  // A running coroutine must not wait on itself: RunCoroSlice would
  // re-enter an already-running frame and swap its live stack out
  // mid-execution (self-referential .result through an attribute),
  // corrupting both stacks. Surface it as a catchable error instead.
  if (hf == E().currentCoro_) {
    throw RuntimeError("coroutine cannot observe its own result while running", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Single-worker runtime: a RUNNING frame that is not the current
  // coroutine can only be an ancestor of this nested pump (blocked
  // mid-slice inside its own observation of us). Waiting on it is a wait
  // cycle - without this check the nested RunCoroSlice would hit the
  // double-run guard and abort the process.
  if (!mnParallel_ && hf->state == CORO_RUNNING) {
    RuntimeError cycleError("coroutine wait cycle detected: coroutines are waiting on each other", GetCurrentFileName(),
                            GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    cycleError.setCoroFaultRedelivery(true);
    throw cycleError;
  }
  // Non-executor drive (pool-exec member): the assist branch below parks via
  // the caller's currentCoro_ (which a pool thread does not have), and the
  // nested path is the coordinator's pump (readyQueue_ iteration, pending-
  // wake drain, the blocking event-loop pump) - coordinator-only territory
  // a pool thread must never touch. The target was enqueued on the scheduler
  // queue (parallel) or readyQueue_ (single worker) by its creator, so the
  // coordinator/workers advance it; park and wait.
  if (E().schedWorkerId_ < 0) {
    return PoolThreadWaitDone(hf, deadline);
  }
  // Nested-pump native stack accounting: every re-entrant wait drive pins
  // RunCoroUntilDone + RunCoroSlice native frames (tens of KB per level), and
  // a chain of `co X(); X.wait()` recursed natively with no cap - ~91 levels
  // exhausted the 8MB main stack and died on the guard page (silent
  // SIGBUS/SIGILL with empty forensics, the dump writer itself faulting).
  // Throw a catchable RuntimeError BEFORE pinning more frames, at a depth
  // whose stack cost is bounded well under the thread stack budget; the
  // parked-chain guard (resultPinFor hops) never sees this recursion because
  // local slicing does not park.
  //
  // Stacked-pump escape hatch: a depth at the cap does not always mean user
  // recursion. The round-robin pump runs READY coroutines inline while its
  // drive target is blocked, so N concurrently blocked result observers (or
  // a chain of waits) stack N nested pumps - legitimate concurrency that
  // must not surface as a false "chain too deep". A caller with a parkable
  // coroutine context registers as the target's result waiter and parks
  // shortly before the cap instead: the park unwinds the pinned levels (the
  // slice-save path persists the frame), the completion wakes the observer
  // via FinishCoro, and the re-dispatched observation continues at shallow
  // depth. The park threshold keeps headroom below the cap because the park
  // teardown (stack save, registry flushes) runs while every level is still
  // pinned, whereas a plain throw shrinks the stack as it unwinds - the ASan
  // calibration fills the budget to the cap and its teardown overflowed the
  // guard page inside the unwinder when the park sat at the cap itself.
  // Callers without a parkable frame (module top-level .result on the main
  // thread, mainCoro itself) keep the throw at the cap. Parked waiters match
  // the assist branch's semantics: a deadline already past throws here; one
  // expiring mid-park is observed on the target's completion (no per-waiter
  // timer, same as the parallel path).
  static constexpr size_t kParkHeadroomLevels = 4;
  const size_t driveDepth = static_cast<size_t>(E().nestedDriveDepth_);
  HeapFrame *parkSelf = E().currentCoro_;
  // Native-stack floor: the actual guard regardless of per-level frame cost
  // (the level cap is calibrated per compiler; gcc builds pin far larger
  // RunCoroSlice frames than the clang calibration assumed). A breached
  // floor also skips the park escape hatch - the park teardown itself pins
  // frames the remaining reserve cannot hold.
  const bool nativeFloorBreached = E().NativeStackFloorBreached();
  // Safe in both runtimes: the worker threads run 8MB stacks (MnStartWorkers),
  // so the park teardown at depth has the same headroom budget as the main
  // thread; previously the 512KB default worker stack overflowed inside the
  // park unwind before the cap protected anything, which is why this escape
  // was once single-worker only.
  const bool parkable = parkSelf != nullptr && parkSelf != mainCoro_;
  if (!nativeFloorBreached && parkable && driveDepth + kParkHeadroomLevels >= maxWaitDriveDepth_) {
    MnWaitForResult(hf, deadline);
    if (hf->state == CORO_DONE) {
      // Completed in the registration window (or the deadline threw): the
      // pump below returns the result without pinning another level.
      goto depthCapResolved;
    }
  }
  if (nativeFloorBreached || driveDepth >= maxWaitDriveDepth_) {
    throw RuntimeError("coroutine wait chain too deep (native stack budget " + std::to_string(maxWaitDriveDepth_) +
                         " nested pumps" +
                         (nativeFloorBreached ? "; native stack floor breached at depth " : "; depth ") +
                         std::to_string(driveDepth) + "; tune AL_CO_WAIT_CHAIN_DEPTH)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
depthCapResolved:
  ++E().nestedDriveDepth_;
  struct DriveDepthGuard {
    int &d;
    ~DriveDepthGuard() { --d; }
  } driveDepthGuard{E().nestedDriveDepth_};
  // Parallel runtime, worker caller: assist the target - run its slices on
  // this worker (nested-pump semantics, same as the legacy coordinating loop)
  // until it completes; park self ONLY when the target is blocked on I/O or
  // owned by another worker. RunFunctionToCompletion (http handler children)
  // depends on this pump running the target to completion on the calling
  // thread. Main-thread callers (currentCoro_ == null or main itself) use the
  // same assist loop below - only the main thread pumps the event loop.
  if (mnParallel_ && E().currentCoro_ != nullptr && E().currentCoro_ != mainCoro_) {
    // The drive target lives in a C++ local across safepoint arrivals (the
    // pull below removes it from every queue and no registry holds it
    // between slices): register it for the duration of the drive so the
    // collector traces it (the sweep frees unmarked frames regardless of
    // refcount). On every exit path the drive also owns the target's DONE
    // bookkeeping when it completed here (worker pop did not see it), and a
    // non-DONE unqueued SUSPENDED target must be re-enqueued or it strands
    // with no runner. RAII so timeout/fault rethrows cannot skip either.
    struct AssistDriveGuard {
      VM *vm;
      HeapFrame *hf;
      AssistDriveGuard(VM *v, HeapFrame *h) : vm(v), hf(h) {
        if (vm->sched_ != nullptr) {
          std::lock_guard<std::mutex> lock(vm->sched_->mu_);
          vm->sched_->inFlightDrives_.push_back(hf);
        }
      }
      ~AssistDriveGuard() {
        if (vm->sched_ == nullptr) {
          return;
        }
        {
          std::lock_guard<std::mutex> lock(vm->sched_->mu_);
          auto &v = vm->sched_->inFlightDrives_;
          v.erase(std::remove(v.begin(), v.end(), hf), v.end());
        }
        if (hf->state == CORO_DONE) {
          vm->FinishCoro(hf);
        } else if (hf->state == CORO_SUSPENDED && vm->MnCoroUnqueued(hf)) {
          vm->EnqueueRunnable(hf);
        }
      }
    } assistDrive(this, hf);
    while (hf->state != CORO_DONE) {
      if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
        AbandonResultWait(E().currentCoro_, hf);
        throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
      }
      if (hf->state == CORO_WAITING || hf->state == CORO_RUNNING) {
        // Target blocked on I/O or owned by another worker: park self until
        // its completion wakes us. The RUNNING case must park too - without
        // it two coroutines mutually observing each other's .result spin
        // forever (each sees the other RUNNING) and never reach the
        // resultPinFor cycle detection inside MnWaitForResult.
        MnWaitForResult(hf, deadline);
        continue;
      }
      if (MnPullIfQueued(hf)) {
        // We pulled its queue entry: run a slice locally (affinity:
        // lastRunner is refreshed below). The in-slice claim inside
        // RunCoroSlice arbitrates if another runner got there first.
        SliceFaultClassifyGuard classifyGuard(E(), hf, E().sliceNoObserver_);
        RunCoroSlice(hf, StressSliceSize());
      } else if (hf->state == CORO_READY || hf->state == CORO_SUSPENDED) {
        // Not queued and not done: either we just sliced it (SUSPENDED) or
        // another worker owns it (RUNNING). Re-slice unqueued SUSPENDED
        // targets immediately; a concurrent runner of the same target is
        // decided by RunCoroSlice's claim, not here.
        if (hf->state == CORO_SUSPENDED && MnCoroUnqueued(hf)) {
          SliceFaultClassifyGuard classifyGuard(E(), hf, E().sliceNoObserver_);
          RunCoroSlice(hf, StressSliceSize());
        } else {
          MnWaitForResult(hf, deadline);
        }
      }
      // Safepoint arrival every rotation, BOTH runtimes: the barrier request
      // protocol expects the driving executor to consume gcPendingFlag_ at
      // its loop tops (HandleGcThreshold: "single worker: main arrives at
      // its drive/wait loop tops"). The parallel-only gate left the
      // single-worker (lazy-form) pump with no mid-run arrival, so barrier
      // requests from a long single-coroutine run were never consumed -
      // round-deferred data-child pin releases starved and live churn
      // ratcheted for the whole script.
      if (hf->state != CORO_DONE) {
        MnEnterSafepointIfRequested();
      }
    }
    // Acquire-side fence: order the worker's result writes before the read.
    while (!MnIsDone(hf)) {
      std::this_thread::yield();
    }
    if (hf->faulted) {
      ReleaseResultPin(E().currentCoro_, hf);
      ThrowCoroFault(hf);
    }
    ReleaseResultPin(E().currentCoro_, hf);
    return hf->result;
  }
  // Nested RunCoroUntilDone (e.g. coroutine .result accessed inside a native
  // call) runs other coroutines via RunCoroSlice, which leaves E().currentCoro_
  // pointing at the last-run coroutine (or null). Restore the caller's
  // coroutine context on every exit path so subsequent native calls observe
  // the correct heapFrame and CoroBlock can yield properly.
  HeapFrame *savedCoro = E().currentCoro_;
  int stallCount = 0;
  try {
    while (hf->state != CORO_DONE) {
      if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
        AbandonResultWait(E().currentCoro_, hf);
        throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
      }
      if (sysmonActive_) {
        // The main-executor stall injection rides the loop top ahead of the
        // heartbeat refresh so the sysmon observes exactly one staleness
        // window spanning the injected wait.
        MaybeSimulateMainThreadStall();
        sysmon_.Heartbeat();
      }
      MnEnterSafepointIfRequested();
      if (fatalPanicPending_.load(std::memory_order_acquire)) {
        // A worker hit an unrecovered panic: no further user code
        // may run - tear down and exit here (only the coordinator may).
        RunFatalPanicExit();
      }
      DrainPendingWakes();
      DrainExternalSubmits();
      // Loop-top DONE cleanup: frames completed by a previous pass's
      // round-robin get their unified bookkeeping here, outside any slice.
      // The completion accounting (the live-coroutine ceiling) and the
      // waiter wake settle before the next target slice runs, so a spawn
      // right after a wait observes accurate quota state, and wait's DONE
      // fast path meets a frame whose bookkeeping is already done. The
      // FinishCoro and the entry removal stay paired (FinishCoro consumes
      // the entry's backing pin), and running them between slices keeps
      // the safety window of the exit sweep below: no nested drive is
      // polling the queue, and no waiter can register mid-drain.
      for (size_t ri = 0; ri < readyQueue_.size();) {
        auto *remaining = readyQueue_[ri];
        if (remaining->state == CORO_DONE) {
          FinishCoro(remaining);
          EraseReadyQueueEntry(readyQueue_, remaining);
        } else {
          ++ri;
        }
      }
      int totalInsts = 0;
      LOG_V << "RunCoroUntilDone: loop top hf=" << (void *)hf << " state=" << CoroStateStr(hf->state)
            << " readyQueue=" << (int)readyQueue_.size();
      // Parallel runtime: a coroutine owned by the scheduler queue is being
      // executed by workers - do not double-run it here. The main thread
      // still runs its OWN coroutines (mainCoro + main-thread ephemerals);
      // for those the in-slice claim inside RunCoroSlice arbitrates against
      // any concurrent assist-loop runner - exactly one owner per slice.
      if (!mnParallel_ || !hf->schedOwned) {
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] rud-nested hf=%p id=%llu drive=%p tid=%s\n", (void *)hf,
                       (unsigned long long)hf->logCoroId, (void *)hf, GetTidStr().c_str());
        }
        SliceFaultClassifyGuard classifyGuard(E(), hf, E().sliceNoObserver_);
        totalInsts += RunCoroSlice(hf, StressSliceSize());
      }
      if (hf->state == CORO_DONE) {
        // The result is already available - return it immediately instead of
        // falling through to the I/O-wait branch below. When a function returns
        // exactly at the slice yield budget boundary, RunCoroSlice leaves only
        // the root frame and saves the coroutine as SUSPENDED; the next slice
        // pops the root frame (0 instructions) and completes it. Without this
        // early exit the loop kept going, and with totalInsts==0 plus another
        // coroutine WAITING (e.g. a client http.get whose response this handler
        // is about to produce) it blocked in lang::RunEventLoop until an
        // unrelated timeout event fired, stalling the whole request.
        break;
      }
      // Cooperative rotation contract: a coroutine parked by its
      // own bare `yield` stays frozen out of the rotation while its handle is
      // held, so the parked-at-yield observation ("suspended") is
      // deterministic on every platform and under stress preemption. The
      // queue owns exactly one reference: refcount == 1 means every user
      // handle was dropped - a fire-and-forget worker whose progress depends
      // on the rotation, or an abandoned coroutine reclaimable only by
      // running to completion - and both rotate normally. Held handles keep
      // the coroutine frozen until .result/wait drives it; the
      // kYieldParkFreezeMs valve bounds the freeze for handles that are
      // never observed.
      const bool pumpTargetBlocked = (hf->state == CORO_WAITING);
      const int64_t nowMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count();
      for (size_t ri = 0; ri < readyQueue_.size();) {
        auto *other = readyQueue_[ri];
        if (other == hf) {
          ++ri;
          continue;
        }
        // A mid-park-teardown frame (stack still live in the parking
        // thread's executor, a waker may already have flipped it READY) is
        // not dispatchable by state: the in-slice claim would succeed
        // against the woken state and enter with an empty stack. Its
        // teardown flush re-enqueues it once the stack is saved.
        bool dispatchable =
          (other->state == CORO_READY && !other->parkTeardown.load(std::memory_order_seq_cst)) ||
          (other->state == CORO_SUSPENDED &&
           (!other->yieldParked || pumpTargetBlocked || other->refcount.load(std::memory_order_acquire) == 1 ||
            // A requested cancellation lifts the yield-park
            // freeze: the cancelled coroutine must receive
            // the injection within one slice, not after the
            // two-second valve.
            other->cancelRequested.load(std::memory_order_acquire) ||
            nowMs - other->yieldParkedAtMs >= kYieldParkFreezeMs));
        if (dispatchable) {
          LOG_V << "RunCoroUntilDone: round-robin run other hf=" << (void *)other
                << " (state=" << CoroStateStr(other->state) << ")";
          if (CoroTraceEnabled()) {
            std::fprintf(stderr, "[COROTRACE] rud-roundrobin other=%p id=%llu drive=%p tid=%s\n", (void *)other,
                         (unsigned long long)other->logCoroId, (void *)E().observerDriveTarget_, GetTidStr().c_str());
          }
          // The in-slice claim inside RunCoroSlice arbitrates against worker
          // runners of the same frame (stale dual-queue entries included).
          totalInsts += RunCoroSlice(other, StressSliceSize());
          ++ri;
        } else if (other->state == CORO_DONE) {
          // Legacy DONE cleanup (readyQueue_-owned coroutines): the unified
          // DONE bookkeeping (teardowns, waiter wake, ownership unref) -
          // FinishCoro is idempotent, so a frame the worker pop path or an
          // assist drive already finished is a no-op here.
          FinishCoro(other);
          EraseReadyQueueEntry(readyQueue_, other);
        } else {
          ++ri;
        }
      }
      // A slice driven by this sweep may have woken a frame that the sweep
      // already passed (FinishCoro flips a result waiter READY; the
      // swap-remove DONE cleanup also reorders the queue). Re-sweep once
      // before considering the blocking pump: without this, the pump swallows
      // the wait target's own wakeup event and the woken READY frame sits
      // undriven while the target resumes and observes it mid-state
      // (undriven waitAll worker, deterministic on slow pump platforms).
      bool resweep = false;
      for (size_t ri = 0; ri < readyQueue_.size(); ++ri) {
        auto *other = readyQueue_[ri];
        if (other == hf || other == nullptr) {
          continue;
        }
        if ((other->state == CORO_READY && !other->parkTeardown.load(std::memory_order_seq_cst))) {
          resweep = true;
          break;
        }
      }
      if (resweep) {
        continue;
      }
      // Real progress marker for the sysmon's quiescent-pump check: a round
      // that ran instructions must reset the streak (the heartbeat alone is
      // re-fed by the blocking pump's kick cycle without any coroutine
      // having run).
      if (totalInsts > 0 && sysmonActive_) {
        sysmon_.NoteProgress();
      }
      // Detect I/O-wait: any coroutine yielded via CoroBlock - call blocking pump
      // Must check ALL coroutines, not just hf - child coroutines doing I/O may be
      // CORO_WAITING while hf itself is running/suspended waiting for child's .result
      bool anyWaiting = (hf->state == CORO_WAITING);
      for (size_t ri = 0; ri < readyQueue_.size(); ++ri) {
        if (readyQueue_[ri]->state == CORO_WAITING) {
          anyWaiting = true;
          break;
        }
      }
      if (!anyWaiting) {
        // Scheduler-owned coroutines parked on timers/native I/O never enter
        // the observer's readyQueue_; without the registry check the blocking
        // pump below is skipped and their wakeups are never delivered.
        anyWaiting = HasParkedNativeCoroWaiting();
      }
      LOG_V << "RunCoroUntilDone: hf state=" << CoroStateStr(hf->state) << " totalInsts=" << totalInsts
            << " anyWaiting=" << (int)anyWaiting;
      if (anyWaiting) {
        // lang::EventLoop pump
        bool stillWaiting = (hf->state == CORO_WAITING);
        if (!stillWaiting) {
          for (size_t ri = 0; ri < readyQueue_.size(); ++ri) {
            if (readyQueue_[ri]->state == CORO_WAITING) {
              stillWaiting = true;
              break;
            }
          }
        }
        if (!stillWaiting) {
          // Same registry fallback as the anyWaiting scan above: the event
          // loop pump cannot deliver scheduler-owned completions, so a
          // scheduler-owned parked coroutine is still waiting no matter what
          // it just pumped.
          stillWaiting = HasParkedNativeCoroWaiting();
        }
        LOG_D << "RunCoroUntilDone: after event loop pump stillWaiting=" << (int)stillWaiting;
        // If any coroutine executed instructions this round (totalInsts > 0), there
        // is potential for progress from SUSPENDED coroutines (e.g. a spin loop before
        // calling feedInput). However, posted I/O completion callbacks from background
        // threads must also be processed promptly. Call ProcessPosts (non-blocking)
        // instead of skipping the event loop entirely - otherwise RunEventLoop may
        // block on epoll_wait waiting for stdin while the only data source (feedInput)
        // lives in a SUSPENDED coroutine that cannot run.
        if (totalInsts > 0) {
          stallCount = 0;
          if (stillWaiting && eventLoop_ != nullptr) {
            LOG_D << "RunCoroUntilDone: non-blocking LangEventLoopProcessPosts+FireExpiredTimers";
            LangEventLoopProcessPosts(eventLoop_);
            LangEventLoopFireExpiredTimers(eventLoop_);
            // Do NOT poll stdin unconditionally here. feedInput() wakes blocked
            // coroutines directly, and a poll during another coroutine's
            // execution can fire StdinReadyCallback spuriously under a
            // pseudo-console (CONIN$ records reported pending with no real
            // keystroke), clearing stdinBlockedCoros_ and starving
            // feedInput-driven pairs. Stdin delivery belongs to the
            // fully-stalled RunEventLoop path below.
            //
            // Starvation guard: when coroutine activity is continuous (some
            // coroutine executes instructions every round), that fully-stalled
            // path never runs and a coroutine blocked on stdin starves
            // indefinitely - no watcher callback ever fires. Time-gate a
            // single NON-blocking poll so delivery resumes: the generous
            // interval keeps normal workloads on the cheap path above, and it
            // arms only while a stdin reader is actually waiting. allowEof
            // stays false so EOF semantics remain with the fully-stalled path.
            // Stdout starvation guard (mirrors the stdin one below): when
            // coroutine activity is continuous, the fully-stalled
            // RunEventLoop path never runs and a coroutine parked on a full
            // stdout buffer starves - its writability wakeup is an fd event
            // that only an event-loop pass delivers. Time-gate a blocking
            // event pass so the parked write resumes.
            if (!stdoutBlockedCoros_.empty()) {
              const auto nowMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                         std::chrono::steady_clock::now().time_since_epoch())
                                                         .count());
              if (nowMs >= starvedStdoutPollAtMs_) {
                starvedStdoutPollAtMs_ = nowMs + kStarvedStdoutPollIntervalMs;
                lang::RunEventLoop(eventLoop_);
              }
            }
            if (HasStdinBlockedCoros()) {
              const auto nowMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                         std::chrono::steady_clock::now().time_since_epoch())
                                                         .count());
              if (nowMs >= starvedStdinPollAtMs_) {
                // StdinReadyCallback stops the loop after every firing and only
                // RunEventLoop's entry clears the flag; this direct poll must
                // reset it or every poll early-returns.
                LangEventLoopResetStop(eventLoop_);
                LangEventLoopPollStdin(eventLoop_, false);
                starvedStdinPollAtMs_ = nowMs + kStarvedStdinPollIntervalMs;
              }
            } else {
              starvedStdinPollAtMs_ = 0;
            }
          }
        } else if (stillWaiting && eventLoop_ != nullptr) {
          // Block on event loop: it handles posted completions from background
          // I/O threads (BlockingWorkQueue + CoroCompletionHub), stdin watchers,
          // and timers. The internal postFd is always in the epoll set so
          // completions are always deliverable even without external watchers.
          // Pump-quiescence deadlock backstop: the park-time check
          // is conservative while other slices are live, so a mutual park that
          // raced past it reaches here instead - nothing running, nothing
          // queued, no native completion pending, no event-loop work. Blocking
          // now would never wake. An observer deadline vetoes: the wait can
          // still time out.
          LOG_D << "RunCoroUntilDone: blocking lang::RunEventLoop (totalInsts=" << totalInsts << ")";
          // Quiescent-pump tracking (sysmon watchdog): evaluated BEFORE any
          // kick/deadline timer is armed - those are poll timers, not real
          // wakeups. Quiescent = nothing ran this round AND the loop has no
          // watchers/timers/pending posts that could deliver progress; an
          // armed stdin/stdout watcher (interactive wait) is legitimately
          // unbounded and resets the streak instead.
          if (sysmonActive_) {
            sysmon_.PumpEntry(!lang::HasWatchers(eventLoop_));
          }
          void *deadlineTimer = nullptr;
          void *parallelKickTimer = nullptr;
          if (deadline != nullptr) {
            const auto remainingMs =
              std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now())
                .count();
            if (remainingMs > 0) {
              // Wake the blocking pump when the deadline passes: the timer
              // stops the loop so the top-of-loop deadline check can throw
              // TimeoutError. Deleted below if the loop returned early.
              // Floor at 1ms: a sub-millisecond remainder truncates to 0 and
              // would leave the blocking pump with NO wakeup at all (the
              // deadline can never fire), wedging the wait forever.
              deadlineTimer = LangEventLoopAddTimer(
                eventLoop_, static_cast<uint32_t>(std::max<int64_t>(remainingMs, 1)),
                [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
            }
          }
          // Parallel runtime: a worker's main-coroutine wakeup (readyQueue_
          // push + posted stop) can race this blocking entry - a stop fired
          // before entry is consumed by the entry-time flag clear. Arm a
          // bounded re-check timer EVEN WITH a deadline armed: worker-side
          // progress (e.g. a safepoint GC or a parked-wakeup flush) must be
          // re-checked at the loop top within bounded latency, while the
          // deadline timer only covers the observer's own timeout.
          if (mnParallel_) {
            parallelKickTimer = LangEventLoopAddTimer(
              eventLoop_, 25,
              [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
          }
          // Block only when nothing can be missed: with a deadline but no
          // armed timer (expired remainder or AddTimer failure) the loop-top
          // check must run again to throw TimeoutError - blocking here would
          // wait forever with no wakeup armed.
          if (!CopyStdoutBlockedCoros().empty()) {
            // Backstop: a writer parked on a full stdout buffer must never
            // enter this blocking wait with the writability watch dismissed.
            // The park/dismiss lock protocol keeps them in step; this covers
            // a WatchFd registration failure (logged) and any future path
            // that grows the list without re-arming the watch.
            EnsureStdoutWatcher();
          }
          if (deadline == nullptr || deadlineTimer != nullptr || parallelKickTimer != nullptr) {
            coordinatorPumping_.store(true, std::memory_order_release);
            lang::RunEventLoop(eventLoop_);
            coordinatorPumping_.store(false, std::memory_order_release);
          }
          sysmon_.PumpExit();
          if (deadlineTimer != nullptr) {
            LangEventLoopDelTimer(eventLoop_, deadlineTimer);
          }
          if (parallelKickTimer != nullptr) {
            LangEventLoopDelTimer(eventLoop_, parallelKickTimer);
          }
          // Recovery sweep: drain completions that landed while the loop was
          // exiting (a one-shot kqueue timer event can be dropped during the
          // stop/re-enter window; the timer entry remains until fired, so
          // FireExpiredTimers re-delivers it). Without this, a coroutine
          // parked on I/O whose completion raced the pump exit hangs forever.
          LangEventLoopProcessPosts(eventLoop_);
          LangEventLoopFireExpiredTimers(eventLoop_);
        } else if (stillWaiting && eventLoop_ == nullptr) {
          ++stallCount;
          LOG_D << "RunCoroUntilDone: no pump available, stallCount=" << stallCount;
          if (stallCount >= 100) {
            throw RuntimeError("coroutine stalled on I/O - no event loop available", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
        }
      } else {
        stallCount = 0;
        if (mnParallel_ && totalInsts == 0 && sched_ != nullptr) {
          // Main has nothing runnable and nothing parked on I/O: the target
          // progresses on worker threads. Wait for scheduler activity (new
          // work or a GC request) instead of burning the core; the deadline
          // check at the loop top still fires because the wait is bounded.
          std::unique_lock<std::mutex> lock(sched_->mu_);
          sched_->cv_.wait_for(lock, std::chrono::milliseconds(2),
                               [this] { return !sched_->AllQueuesEmpty() || sched_->gcRequested_; });
        }
        // fd starvation guards for the non-WAITING busy shapes: a
        // channelSelect park suspends the coroutine with a poll timer instead
        // of the WAITING state, and a quantum-preempted frame lands here
        // mid-work - so a busy rescan (a TUI frame loop re-dispatching each
        // round) never reaches the anyWaiting pump above. Without these
        // time-gated polls an fd watcher (stdin delivery) starves for as
        // long as the busy shape persists. ProcessPosts lands the watcher
        // registration a park posted; the gates keep normal workloads on the
        // cheap path; a parked stdout writer needs a real event-loop pass
        // (its writability event only fires there), stdin needs one
        // non-blocking availability check. EOF semantics stay with the
        // fully-stalled path.
        //
        // The stdout arm stays POSIX-only (writability delivery differs on
        // Windows); the stdin arm is record-vs-keystroke gated now: the
        // Windows console reports pending CONIN$ records (focus/pointer
        // events) with no real keystroke, but StdinReadyCallback only wakes
        // waiters when the firing actually enqueued data - a record-only
        // firing consumes the noise records and leaves the registration
        // intact, so the busy-path poll can fire freely without the
        // spurious-wake churn that moved stdin delivery to the fully-stalled
        // pass. The POSIX check is gated by FIONREAD byte counts.
        if (eventLoop_ != nullptr && totalInsts > 0 && (HasStdinBlockedCoros() || !stdoutBlockedCoros_.empty())) {
          LangEventLoopProcessPosts(eventLoop_);
          const auto nowMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
              .count());
          if (!stdoutBlockedCoros_.empty() && nowMs >= starvedStdoutPollAtMs_) {
#ifndef _WIN32
            starvedStdoutPollAtMs_ = nowMs + kStarvedStdoutPollIntervalMs;
            // Bounded pass: the select poll timer and StdoutWritableCallback
            // both stop the loop; the kick backstops a pass with nothing armed.
            void *kick = LangEventLoopAddTimer(
              eventLoop_, 25,
              [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
            lang::RunEventLoop(eventLoop_);
            LangEventLoopDelTimer(eventLoop_, kick);
            LangEventLoopProcessPosts(eventLoop_);
            LangEventLoopFireExpiredTimers(eventLoop_);
#endif
          }
          if (HasStdinBlockedCoros()) {
            if (nowMs >= starvedStdinPollAtMs_) {
              // StdinReadyCallback stops the loop after every firing; the
              // direct poll must reset the flag or every poll early-returns.
              LangEventLoopResetStop(eventLoop_);
              LangEventLoopPollStdin(eventLoop_, false);
              starvedStdinPollAtMs_ = nowMs + kStarvedStdinPollIntervalMs;
            }
          } else {
            starvedStdinPollAtMs_ = 0;
          }
        }
      }
    }
  } catch (...) {
    E().currentCoro_ = savedCoro;
    ::lang::log::SetCoroutineId(savedCoro != nullptr ? savedCoro->logCoroId : 0);
    throw;
  }
  E().currentCoro_ = savedCoro;
  ::lang::log::SetCoroutineId(savedCoro != nullptr ? savedCoro->logCoroId : 0);
  LOG_D << "RunCoroUntilDone: hf=" << (void *)hf << " finished (state=" << CoroStateStr(hf->state)
        << ", readyQueue=" << (int)readyQueue_.size() << ")";
  // Acquire-side completion fence: the loop may exit on a racy plain-state
  // read; make sure the worker's result-slot writes are visible before the
  // result is captured below (mutex handoff with FinishCoro).
  while (!MnIsDone(hf)) {
    std::this_thread::yield();
  }
  // Capture the result BEFORE cleanup - the cleanup below GcUnref's (and may
  // free) every DONE coroutine, including hf, so reading hf->result afterwards
  // would be use-after-free.
  Slot mainResult = hf->result;
  // Release the observer pin AFTER capturing the result (the pin may be the
  // last reference keeping this DONE coroutine readable).
  ReleaseResultPin(savedCoro, hf);
  // Parallel runtime: main resumes mid-slice after a nested wait - refresh
  // its module-root vars from the namespace attrs (worker stores landed in
  // attrs while main was waiting).
  if (mnParallel_ && savedCoro != nullptr) {
    SyncModuleRootFromAttrs(savedCoro, "until-done-exit", true);
  }
  // A fault recorded silently at the DONE boundary (the honest-cancel result
  // discard, or any post-slice fault record) never escaped as a C++
  // exception, so no slice-end rethrow carried it: the observer rethrows
  // here in BOTH runtimes, or .result would hand out the voided result.
  // Mid-slice escaping faults unwind through the pump's catch above and
  // never reach this point, so this cannot double-deliver.
  if (hf->faulted) {
    ThrowCoroFault(hf);
  }
  // Exit drain (single-executor form; the parallel form drains its worker
  // queues in MnShutdownWorkers). The drive target is the main coroutine and
  // it finished: run the still-runnable coroutines on readyQueue_ round-robin
  // until a full sweep makes no progress, so a spawned child that is runnable
  // keeps the parallel form's guarantee (runs to completion or its next
  // block). Frames blocked on I/O stay parked (the process exits, the same
  // abandonment the parallel form applies). A frame with a requested
  // cancellation runs like any other runnable frame: the cancellation is
  // delivered at its first handler point, the same way the parallel form's
  // workers deliver it. A frame parked at its own bare `yield` runs as well:
  // main has finished, no handle can observe it any more, so the yield-park
  // freeze that keeps the "suspended" observation deterministic on this form
  // has nothing left to protect (a worker resumes such a frame too).
  // Slices run like the round-robin pump above, not as an observation drive:
  // a fault is contained on the handle and counted by FinishCoro. A
  // suspended generator stays out: its iterator drives it, and the parallel
  // form's exit drain leaves it suspended as well.
  // AL_CO_EXIT_DRAIN=0 restores the drop-at-exit behavior.
  if (!mnParallel_ && exitDrain_ && hf == mainCoro_.load(std::memory_order_acquire)) {
    bool progress = true;
    while (progress) {
      progress = false;
      for (size_t ri = 0; ri < readyQueue_.size();) {
        auto *other = readyQueue_[ri];
        if (other == nullptr || other == hf) {
          ++ri;
          continue;
        }
        if (other->state == CORO_DONE) {
          FinishCoro(other);
          EraseReadyQueueEntry(readyQueue_, other);
          progress = true;
          continue;
        }
        const bool tearingDown = other->parkTeardown.load(std::memory_order_seq_cst);
        const bool dispatchable =
          !tearingDown && (other->state == CORO_READY || (other->state == CORO_SUSPENDED && !other->isGenerator));
        if (!dispatchable) {
          ++ri;
          continue;
        }
        RunCoroSlice(other, StressSliceSize());
        if (other->state == CORO_DONE) {
          FinishCoro(other);
          // The slice ran nested drives (an h.result observer): readyQueue_
          // may have shrunk or shifted under this loop's index - remove by
          // identity, never by the stale index.
          EraseReadyQueueEntry(readyQueue_, other);
        } else {
          ++ri;
        }
        progress = true;
      }
    }
  }
  // Clean up only DONE coroutines from readyQueue_ (preserve READY/SUSPENDED ones such
  // as mainCoro which may still be running in an outer RunCoroUntilDone context).
  DrainPendingWakes();
  for (size_t ri = 0; ri < readyQueue_.size();) {
    auto *remaining = readyQueue_[ri];
    if (remaining->state == CORO_DONE) {
      // Unified DONE bookkeeping (same contract as the round-robin sweep).
      FinishCoro(remaining);
      EraseReadyQueueEntry(readyQueue_, remaining);
    } else {
      ++ri;
    }
  }
  return mainResult;
}

}  // namespace vm
}  // namespace lang
