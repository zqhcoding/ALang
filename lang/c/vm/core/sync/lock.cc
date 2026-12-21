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

// Locking and structured-concurrency primitives:
// mutex/atomic/coScope/waitGroup methods, the wg.wait and waitAny
// timeout machinery, and the cancellation-time detach paths,
// extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"

#include <chrono>
#include <mutex>
#include <vector>

namespace lang {
namespace vm {

// Release every coroutine parked in wg.wait(). CoroUnblock dedups the
// readyQueue_ push: a waiter is still queued while CORO_WAITING (nothing
// removes it), so a plain push_back here would queue the same HeapFrame
// twice and the DONE sweep would GcUnref it once per entry - stealing
// references from other holders and freeing the coroutine while user
// handles still point at it.

// Timeout timer state for wg.wait(timeoutMs): the timer wakes the parked
// waiter at the deadline; the re-dispatched wait() re-enters the intrinsic,
// sees counter > 0 with an expired deadline, and throws TimeoutError. The
// dead-handshake mirrors ChannelSelectState: the runner disposes the state
// under the lock before the timer callback can touch it.
struct WgWaitState {
  VM *vm;
  HeapFrame *hf;
  void *loop;
  void *timer;
  std::chrono::steady_clock::time_point deadline{};
  std::mutex mu;
  bool dead{false};
};

static void WgWaitTimerCb(void *ctx, int, uint32_t) {
  auto *st = static_cast<WgWaitState *>(ctx);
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
  // CoroUnblock kicks the event loop itself (kick-eventloop), which is what
  // gets the parked waiter's runner to dispatch the wake. Unlike the select
  // poll timer this callback must NOT StopEventLoop: a lingering stopped
  // flag would make every later RunEventLoop early-return and permanently
  // stop timer dispatches for the whole VM.
  if (vm != nullptr && hf != nullptr) {
    vm->CoroUnblock(hf, nullptr);
  }
}

void VM::WgWaitTeardown(HeapFrame *hf) {
  if (hf == nullptr || hf->wgWaitState == nullptr) {
    return;
  }
  auto *st = static_cast<WgWaitState *>(hf->wgWaitState);
  hf->wgWaitState = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    st->dead = true;
  }
  if (st->timer != nullptr && eventLoop_ != nullptr) {
    LangEventLoopDelTimer(eventLoop_, st->timer);
  }
  delete st;
}

void VM::WakeWaitGroupWaiters(WaitGroupData *data) {
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] wg-wake waiters=%zu\n", data->waiters.size());
  }
  for (auto *hf : data->waiters) {
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] wg-wake-one hf=%p id=%llu state=%d\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->state);
    }
    CoroUnblock(hf, nullptr);
  }
  data->waiters.clear();
}

// ============================ mutex/atomic/coScope ============================

Slot VM::HandleMutexMethod(Object *m, const std::string &method, const SlotArgsView &args, bool *parked) {
  // Track mutex ownership on the frame's held-mutex list (see
  // MutexData::nextOwned). Called with data->mu held by the acquiring frame.
  struct OwnedList {
    static void Push(HeapFrame *self, MutexData *data, size_t depth) {
      if (self == nullptr) {
        return;
      }
      data->nextOwned = self->ownedMutexes;
      // Acquisition frame depth: PopFrame releases entries whose acquiring
      // frame has been popped (return-without-unlock or an exception unwind
      // past the critical section into a live coroutine's catch).
      data->ownedFrameDepth = depth;
      self->ownedMutexes = data;
    }
    // Drop one mutex from the frame's held-mutex list (data->mu held).
    static void Remove(HeapFrame *self, MutexData *data) {
      if (self == nullptr) {
        return;
      }
      for (MutexData **pp = &self->ownedMutexes; *pp != nullptr; pp = &(*pp)->nextOwned) {
        if (*pp == data) {
          *pp = data->nextOwned;
          data->nextOwned = nullptr;
          return;
        }
      }
    }
  };
  MutexData *data = m->mutexData;
  if (data == nullptr) {
    throw TypeError("invalid mutex object", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  *parked = false;
  HeapFrame *self = E().currentCoro_;
  // Parallel-safe: the lock covers the state check and waiter registration.
  // A parked path RETURNS (lock released); its resume re-enters this method.
  std::lock_guard<std::mutex> dataLock(data->mu);

  if (method == "lock") {
    if (!args.empty()) {
      throw TypeError("lock() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    // A caller already parked in the waiter queue must never consume the
    // dead-owner reclaim below: the reclaim hands the lock to its taker
    // immediately, which would jump every waiter parked ahead of it (the
    // reclaim exists for FRESH callers arriving before the detach path
    // transfers ownership; a re-entering parked waiter keeps its place).
    bool alreadyQueued = false;
    if (self != nullptr) {
      for (const auto &w : data->waiters) {
        if (w.hf == self) {
          alreadyQueued = true;
          break;
        }
      }
    }
    // Dead-owner reclamation: an owner that faulted, was cancelled, or
    // completed while holding the lock would otherwise wedge it forever
    // (no release path exists). A DONE owner can never unlock, so treat the
    // lock as free. (The frame outlives this check: MutexData::owner is
    // GC-traced with the waiters.)
    if (!alreadyQueued && data->locked && data->owner != nullptr && data->owner->state == CORO_DONE) {
      data->locked = false;
      data->owner = nullptr;
    }
    if (self != nullptr) {
      for (auto &w : data->waiters) {
        if (w.hf == self) {
          if (w.acquired && data->owner == self) {
            // unlock() transferred ownership to us; drop the waiter entry.
            data->waiters.erase(std::remove_if(data->waiters.begin(), data->waiters.end(),
                                               [self](const MutexWaiter &w) { return w.hf == self; }),
                                data->waiters.end());
            self->mutexState = nullptr;
            OwnedList::Push(self, data, E().frameDepth_);
            return Slot::Void();
          }
          self->mutexState = data;
          try {
            CoroBlock(self);
          } catch (...) {
            // CoroBlock refused (nested-native block): unwind the stale
            // registration inline (data->mu held) - see the fresh park.
            self->mutexState = nullptr;
            for (auto it = data->waiters.begin(); it != data->waiters.end(); ++it) {
              if (it->hf == self) {
                data->waiters.erase(it);
                break;
              }
            }
            throw;
          }
          *parked = true;
          return Slot::Void();
        }
      }
    }
    if (!data->locked) {
      data->locked = true;
      data->owner = self;
      OwnedList::Push(self, data, E().frameDepth_);
      return Slot::Void();
    }
    if (self == nullptr) {
      throw RuntimeError("mutex lock would block the main coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    // the MAIN coroutine must never block on a mutex - a
    // contended lock throws immediately (the guard used to compare against
    // nullptr, dead code since main runs as a coroutine frame). Sub-coros
    // fall through to the all-asleep deadlock check like every park.
    if (self == mainCoro_) {
      throw RuntimeError("mutex lock would block the main coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    MutexWaiter w{self, false};
    data->waiters.push_back(w);
    self->mutexState = data;
    try {
      CoroBlock(self);
    } catch (...) {
      // CoroBlock refused (nested-native block): unwind the registration
      // inline - data->mu is held here and MutexDetachParked would re-lock
      // it (std::mutex is not recursive). A failed parker never owns the
      // lock, so no transfer is involved.
      self->mutexState = nullptr;
      for (auto it = data->waiters.begin(); it != data->waiters.end(); ++it) {
        if (it->hf == self) {
          data->waiters.erase(it);
          break;
        }
      }
      throw;
    }
    *parked = true;
    return Slot::Void();
  }

  if (method == "unlock") {
    if (!data->locked || data->owner != self) {
      throw RuntimeError("unlock called by non-owner", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    OwnedList::Remove(self, data);
    MutexTransferOwnership(data);
    return Slot::Void();
  }

  if (method == "tryLock") {
    // Same queue-jump guard as lock(): a caller already parked in the
    // waiter queue must not steal the lock through the dead-owner reclaim;
    // its tryLock honestly reports false and keeps its parked place.
    bool alreadyQueued = false;
    if (self != nullptr) {
      for (const auto &w : data->waiters) {
        if (w.hf == self) {
          alreadyQueued = true;
          break;
        }
      }
    }
    if (!alreadyQueued && data->locked && data->owner != nullptr && data->owner->state == CORO_DONE) {
      data->locked = false;
      data->owner = nullptr;
    }
    if (data->locked) {
      return Slot::Bool(false);
    }
    data->locked = true;
    data->owner = self;
    OwnedList::Push(self, data, E().frameDepth_);
    return Slot::Bool(true);
  }

  throw AttributeError("mutex has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

Slot VM::HandleAtomicMethod(Object *a, const std::string &method, const SlotArgsView &args) {
  AtomicData *data = a->atomicData;
  if (data == nullptr) {
    throw TypeError("invalid atomic object", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  if (method == "get") {
    if (!args.empty()) {
      throw TypeError("get() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    return Slot::Int(data->value.load(std::memory_order_acquire));
  }
  if (method == "set") {
    if (args.size() != 1 || !args[0].IsInt()) {
      throw TypeError("set(v) requires one int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    data->value.store(args[0].GetInt(), std::memory_order_release);
    return Slot::Void();
  }
  if (method == "add") {
    if (args.size() != 1 || !args[0].IsInt()) {
      throw TypeError("add(n) requires one int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    const int64_t old = data->value.fetch_add(args[0].GetInt(), std::memory_order_acq_rel);
    return Slot::Int(old);
  }
  if (method == "swap") {
    if (args.size() != 1 || !args[0].IsInt()) {
      throw TypeError("swap(v) requires one int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    const int64_t old = data->value.exchange(args[0].GetInt(), std::memory_order_acq_rel);
    return Slot::Int(old);
  }
  if (method == "cas") {
    if (args.size() != 2 || !args[0].IsInt() || !args[1].IsInt()) {
      throw TypeError("cas(old, new) requires two ints", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    // Go-style CAS loop is unnecessary for a single compare_exchange; a
    // concurrent writer between the load and the exchange makes it fail,
    // which is exactly the cas(old, new) contract.
    int64_t expected = args[0].GetInt();
    const bool ok = data->value.compare_exchange_strong(expected, args[1].GetInt(), std::memory_order_acq_rel);
    return Slot::Bool(ok);
  }
  throw AttributeError("atomic has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

Slot VM::HandleScopeMethod(Object *sc, const std::string &method, const SlotArgsView &args, bool *parked) {
  ScopeData *data = sc->scopeData;
  if (data == nullptr) {
    throw TypeError("invalid coScope object", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  *parked = false;

  if (method == "run") {
    if (args.size() != 1) {
      throw TypeError("run(fn) requires exactly 1 argument (use closures for state)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    const Slot &fn = args[0];
    if (fn.Type() != SlotFunction && fn.Type() != SlotGraph) {
      throw TypeError("run(fn) requires a function", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    // Spawn: fn() with no extra args; reuse SpawnCoroFromStack by laying out
    // [fn] on the stack in the co layout.
    CurrentStack().EmplaceBack(fn);
    HeapFrame *hf = SpawnCoroFromStack(0);
    // SpawnCoroFromStack pushes the coroutine handle slot (the `co`
    // instruction's expression value) onto the caller's operand stack. The
    // method-call contract consumes [obj, args...] and pushes the method's
    // own result, so the spawn's slot must come off here: leaving it
    // strands one operand-stack slot per run(), and the shifted pop
    // accounting keeps the receiver copy pinned at the operand-stack bottom
    // for the rest of the frame's life (module top-level frames live to
    // process exit, so the scope object never becomes collectable).
    CurrentStack().PopBack();
    {
      // Lock covers ONLY the registration: a concurrent wait() joins with
      // no lock held, so a child registering into the scope during the join
      // must not deadlock against it (the same property waitGroup add()
      // guarantees; std::mutex is not recursive, and the single-threaded
      // drive would self-deadlock on a method-held lock).
      std::lock_guard<std::mutex> dataLock(data->mu);
      data->children.push_back(hf);
    }
    // The scope is a registered observer of this child: a child fault is
    // delivered at sc.wait (fail-fast), never treated as unobserved.
    hf->scopeObserved.store(true, std::memory_order_release);
    // KEEP the creation GcRef: the scope holds the child's reference (the
    // caller's handle slot is optional and may be dropped). Without it a
    // handle-less child is freed by its own FinishCoro while the scope still
    // iterates children - ASan use-after-free reading faultMessage. Released
    // when the scope object dies (UnrefChildSlots/ClearChildSlots).
    return Slot::Coro(hf);
  }

  if (method == "wait") {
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
    // The join drives children with NO scope lock held: a child calling
    // sc.run() during the wait stays legal and cannot self-deadlock the
    // single-threaded drive on the non-recursive scope mutex. Children
    // registered DURING the join (by the children themselves) are picked up
    // by the re-scan, so the join still covers them.
    std::vector<HeapFrame *> joined;
    HeapFrame *firstFault = nullptr;
    bool timedOut = false;
    for (;;) {
      std::vector<HeapFrame *> children;
      {
        std::lock_guard<std::mutex> dataLock(data->mu);
        children = data->children;
      }
      bool anyNew = false;
      for (HeapFrame *child : children) {
        if (std::find(joined.begin(), joined.end(), child) != joined.end()) {
          continue;
        }
        anyNew = true;
        if (child->state == CORO_DONE) {
          // Release the observer pin a drive may have taken on this child
          // in an earlier pass (defensive: ReleaseResultPin matches on the
          // pin identity itself).
          joined.push_back(child);
          ReleaseResultPin(E().currentCoro_, child);
          if (child->faulted && firstFault == nullptr) {
            firstFault = child;
          }
          continue;
        }
        try {
          RunCoroUntilDone(child, hasDeadline ? &deadline : nullptr);
        } catch (TimeoutError &) {
          // the timeout must still cancel the still-running
          // children - swallow here and fall through to the fail-fast block
          // (which cancels and throws the scope's own TimeoutError).
          timedOut = true;
          break;
        }
        joined.push_back(child);
        ReleaseResultPin(E().currentCoro_, child);
        if (child->faulted && firstFault == nullptr) {
          firstFault = child;
        }
      }
      if (timedOut || !anyNew) {
        break;
      }
    }
    // Fail-fast: cancel every still-running child on any fault/timeout
    // (fresh snapshot: late adds must not escape the cancellation).
    bool cancelled = false;
    std::vector<HeapFrame *> allChildren;
    {
      std::lock_guard<std::mutex> dataLock(data->mu);
      allChildren = data->children;
    }
    for (HeapFrame *child : allChildren) {
      if (child->state != CORO_DONE) {
        child->cancelDeferred.store(false, std::memory_order_release);
        child->cancelRequested.store(true, std::memory_order_release);
        if (child->state == CORO_WAITING) {
          CoroForceWake(child);
        }
        cancelled = true;
      }
    }
    if (firstFault != nullptr) {
      ThrowCoroFault(firstFault);
    }
    if (cancelled) {
      throw TimeoutError("coScope wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    // Results: children that returned values, in run order.
    List *out = GcNew<List>();
    GcCollector::TempRootGuard outGuard2(reinterpret_cast<GcHeader *>(out));
    out->intMode = false;
    Object *outObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(outObj));
    outObj->className = "list";
    outObj->classCodeIndex = 0;
    outObj->SetListData(out);
    for (HeapFrame *child : allChildren) {
      out->elements.push_back(child->result);
    }
    Slot r = Slot::MakeObject(outObj);
    GcUnref(reinterpret_cast<GcHeader *>(outObj));
    return r;
  }

  throw AttributeError("coScope has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

Slot VM::HandleWaitGroupMethod(Object *wgObj, const std::string &method, const SlotArgsView &args) {
  Slot result;
  WaitGroupData *data = wgObj->waitData;
  if (data == nullptr) {
    throw TypeError("invalid waitGroup object", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  // Parallel-safe: guards counter/waiters. A parked wait returns (releasing
  // the lock); wakeups re-enter this method from the done() path.
  std::lock_guard<std::mutex> dataLock(data->mu);

  if (method == "add") {
    if (args.empty() || args[0].Type() != SlotInt) {
      throw TypeError("wg.add() requires an integer argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    int oldCounter = data->counter;
    const int delta = static_cast<int>(args[0].GetInt());
    // Go sync.WaitGroup.Add panics when the counter would go negative; the
    // cross-to-zero release below stays legal. done() already rejects its
    // underflow - keep add() symmetric so a negative counter can never be
    // staged silently (wait() would then fast-path return forever).
    if (delta < 0 && oldCounter + delta < 0) {
      throw ValueError("wg.add() counter would go below zero", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    data->counter += delta;
    // Go sync.WaitGroup semantics: a negative delta that brings the counter
    // to zero releases the waiters. Without this a waiter parked in wg.wait()
    // would block forever (no done() call is ever coming to wake it).
    if (oldCounter > 0 && data->counter <= 0) {
      WakeWaitGroupWaiters(data);
    }
    result = Slot::MakeObject(wgObj);
  } else if (method == "done") {
    if (data->counter <= 0) {
      // Negative done - similar to Go's panic
      throw ValueError("wg.done() called more times than wg.add()", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] wg-done wg=%p counter=%d coro=%p\n", (void *)data, data->counter,
                   (void *)E().currentCoro_);
    }
    data->counter--;
    if (data->counter <= 0) {
      WakeWaitGroupWaiters(data);
    }
    result = Slot::MakeObject(wgObj);
  } else if (method == "wait") {
    // wait([timeoutMs]): block until the counter reaches zero. With a
    // deadline the parked waiter is woken by a timer at expiry and the
    // re-dispatched wait throws TimeoutError (same timeout philosophy as
    // coScope.wait / handle.wait; the counter itself is never cancelled).
    // The deadline lives in the park state, NOT in the args: a resume
    // re-enters with the same literal args, and recomputing `now + ms`
    // there would restart the timer forever (never expiring).
    HeapFrame *self = E().currentCoro_;
    std::chrono::steady_clock::time_point deadline{};
    bool hasDeadline = false;
    if (self != nullptr && self->wgWaitState != nullptr) {
      // Resume of a parked timed wait: recover the original deadline.
      auto *st0 = static_cast<WgWaitState *>(self->wgWaitState);
      {
        std::lock_guard<std::mutex> lock(st0->mu);
        deadline = st0->deadline;
        hasDeadline = true;
      }
      WgWaitTeardown(self);
    } else if (args.size() == 1) {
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
    } else if (args.size() > 1) {
      throw TypeError("wait([timeoutMs]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    if (data->counter > 0) {
      // No coroutine context (a native callback on a thread with no running
      // slice): a wait here can never be woken. Refuse like the mutex lock
      // guard instead of enqueueing a nullptr waiter - the next done()
      // would hand the stale entry to CoroUnblock (and the refusal path's
      // erasure is itself guarded by self != nullptr, so the entry would
      // strand forever).
      if (self == nullptr) {
        throw RuntimeError("wg wait would block a thread without a coroutine", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
      }
      // Expiry check with the SAME rounding the timer arming uses: a
      // sub-millisecond remainder truncates to 0ms and must be treated as
      // expired, never parked without a timer (the one-shot timer would
      // never fire again - a silent permanent hang).
      int64_t remainingMs = -1;
      if (hasDeadline) {
        remainingMs =
          std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (remainingMs <= 0) {
          for (size_t i = 0; i < data->waiters.size();) {
            if (data->waiters[i] == self) {
              data->waiters.erase(data->waiters.begin() + static_cast<ssize_t>(i));
            } else {
              ++i;
            }
          }
          if (self != nullptr) {
            self->parkedWg = nullptr;
          }
          throw TimeoutError("wg wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
        }
      }
      data->waiters.push_back(self);
      if (self != nullptr) {
        self->parkedWg = data;
        if (hasDeadline && eventLoop_ != nullptr) {
          auto *st = new WgWaitState{this, self, eventLoop_, nullptr, deadline, {}, false};
          self->wgWaitState = st;
          st->timer = LangEventLoopAddTimer(eventLoop_, static_cast<uint32_t>(remainingMs), WgWaitTimerCb, st);
        }
      }
      try {
        CoroBlock(self);
      } catch (...) {
        // CoroBlock refused (nested-native block): dispose the armed timeout
        // state and unwind the waiter entry inline (data->mu is held here;
        // WgDetachParked would re-lock it). The timer must not fire at a
        // frame that never resumes the wait.
        WgWaitTeardown(self);
        if (self != nullptr) {
          self->parkedWg = nullptr;
          for (size_t i = 0; i < data->waiters.size(); ++i) {
            if (data->waiters[i] == self) {
              data->waiters.erase(data->waiters.begin() + static_cast<ssize_t>(i));
              break;
            }
          }
        }
        throw;
      }
    } else if (self != nullptr) {
      // Fast path (or re-dispatch after the wake consumed our entry): no
      // waiter entry exists anymore.
      self->parkedWg = nullptr;
    }
    result = Slot::Void();
  } else {
    throw AttributeError("unknown waitGroup method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }
  return result;
}

void VM::MutexTransferOwnership(MutexData *data) {
  // data->mu held by the caller. FIFO: transfer ownership directly to the
  // first live waiter (the woken coroutine acquires at transfer time; its
  // re-dispatch only verifies). Skip dead waiters - a cancelled waiter's
  // entry should have been detached at cancel time; this is defense in
  // depth.
  while (!data->waiters.empty() && data->waiters.front().hf != nullptr &&
         data->waiters.front().hf->state == CORO_DONE) {
    data->waiters.pop_front();
  }
  if (!data->waiters.empty()) {
    MutexWaiter &w = data->waiters.front();
    w.acquired = true;
    data->owner = w.hf;
    if (w.hf != nullptr) {
      CoroUnblock(w.hf, nullptr);
    }
  } else {
    data->locked = false;
    data->owner = nullptr;
  }
}

void VM::MutexReleaseFramesAbove(HeapFrame *hf) {
  // Frame-exit release (called from PopFrame): a mutex acquired inside a
  // frame that has been popped can never reach its unlock() again - normal
  // return without unlock, or an exception unwinding past the critical
  // section into a catch that keeps the coroutine ALIVE. The dead-owner
  // reclaim in lock()/tryLock() only fires for DONE owners, so a live owner
  // here would wedge the lock until the process exits. Release every entry
  // whose acquisition depth is above the current frame depth: transfer to
  // queued waiters (FIFO) or free the lock. Runs on the owning thread; the
  // owned list is executor-local.
  if (hf == nullptr || hf->ownedMutexes == nullptr) {
    return;
  }
  MutexData **pp = &hf->ownedMutexes;
  while (*pp != nullptr) {
    MutexData *d = *pp;
    if (d->ownedFrameDepth <= E().frameDepth_) {
      pp = &d->nextOwned;
      continue;
    }
    *pp = d->nextOwned;
    d->nextOwned = nullptr;
    std::lock_guard<std::mutex> lock(d->mu);
    if (d->locked && d->owner == hf) {
      MutexTransferOwnership(d);
    }
  }
}

void VM::MutexDetachParked(HeapFrame *hf) {
  // Cancellation/DONE bookkeeping for a dying frame's mutex state: remove
  // its waiter entries, then release every mutex it still OWNS (it held it
  // when it faulted/cancelled/completed, or it received the ownership
  // transfer and died before re-dispatching into it). Without the release
  // the waiters have no unlocker forever, and the lazy reclaim in
  // lock()/tryLock() hands the lock to a fresh caller that jumped the FIFO
  // queue.
  if (hf == nullptr || (hf->mutexState == nullptr && hf->ownedMutexes == nullptr)) {
    return;
  }
  MutexData *parkData = hf->mutexState;
  hf->mutexState = nullptr;
  MutexData *ownedHead = hf->ownedMutexes;
  hf->ownedMutexes = nullptr;
  // Collect the mutexes to process: the owned list plus the park mutex
  // (a frame can own a mutex it is ALSO parked on only in degenerate
  // user code - process each mutex exactly once).
  std::vector<MutexData *> toProcess;
  for (MutexData *d = ownedHead; d != nullptr; d = d->nextOwned) {
    toProcess.push_back(d);
  }
  if (parkData != nullptr && std::find(toProcess.begin(), toProcess.end(), parkData) == toProcess.end()) {
    toProcess.push_back(parkData);
  }
  for (MutexData *d : toProcess) {
    std::lock_guard<std::mutex> lock(d->mu);
    // Erase the dying frame's waiter entry if still present (it may have
    // received the transfer but died before the re-dispatch consumed it).
    for (auto it = d->waiters.begin(); it != d->waiters.end();) {
      if (it->hf == hf) {
        it = d->waiters.erase(it);
      } else {
        ++it;
      }
    }
    if (d->locked && d->owner == hf) {
      MutexTransferOwnership(d);
    }
  }
}

void VM::WgDetachParked(HeapFrame *hf) {
  // Cancellation-time removal of the frame's wg.wait waiter entry: the stale
  // raw frame pointer was iterated by the next wake (and traced by the GC
  // mark phase) after the frame could be freed.
  if (hf == nullptr || hf->parkedWg == nullptr) {
    return;
  }
  auto *data = static_cast<WaitGroupData *>(hf->parkedWg);
  hf->parkedWg = nullptr;
  std::lock_guard<std::mutex> lock(data->mu);
  for (size_t i = 0; i < data->waiters.size();) {
    if (data->waiters[i] == hf) {
      data->waiters.erase(data->waiters.begin() + static_cast<ssize_t>(i));
    } else {
      ++i;
    }
  }
}

bool VM::HasParkedNativeCoroWaiting() {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  for (auto *hf : nativeParkedCoros_) {
    if (hf->state == CORO_WAITING) {
      return true;
    }
  }
  return false;
}

bool VM::HasWrappedNativeParkWaiting() {
  // Narrower than HasParkedNativeCoroWaiting: only frames parked through
  // CoroBlockWithCleanup carry a wrapped CoroNativeContextEntry, and the
  // entry exists exactly while the module's own native loop drives the
  // wait (CoroUnblock unwraps it at wake). Plain VM parks - channel recv,
  // timers, stdin, wg.wait - register here too but never wrap a context,
  // so they stay subject to the watchdog's quiescent-pump check.
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  for (auto *hf : nativeParkedCoros_) {
    if (hf->state == CORO_WAITING && hf->coroNativeContextWrapped.load(std::memory_order_relaxed) &&
        hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
      return true;
    }
  }
  return false;
}

}  // namespace vm
}  // namespace lang
