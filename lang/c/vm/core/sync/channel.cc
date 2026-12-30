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

// Channel synchronization primitive: VM::HandleChannelMethod
// and the channelSelect machinery, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"

#include <chrono>
#include <mutex>
#include <vector>

namespace lang {
namespace vm {

// ============================ Channel ============================

static const char *kChannelClosedMsg = "channel closed";

static void ChannelPin(const Slot &slot) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ChannelOp);
  if (slot.IsObject()) {
    GcRef(reinterpret_cast<GcHeader *>(slot.GetPtr()));
  }
}

static void ChannelUnpin(const Slot &slot) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ChannelOp);
  if (slot.IsObject()) {
    GcUnref(reinterpret_cast<GcHeader *>(slot.GetPtr()));
  }
}

// channelSelect parked state: rendezvous registrations + deadline timer.
// The select registers one waiter entry per case channel (the selecting
// coroutine's HeapFrame marks the entries) and parks timer-less; a
// completing peer hands off through the registered entry and CoroUnblock
// wakes the select - no poll timer exists. mu guards the delete handshake
// between the deadline timer's callback (event loop thread) and the
// selecting coroutine's runner (a worker thread): the event loop runs
// timer callbacks OUTSIDE timersMutex (they may re-enter timer APIs), so
// LangEventLoopDelTimer cannot tell "already fired and done" from
// "callback in flight right now" - without the handshake the worker's
// resume-path delete raced the in-flight callback (ASan: heap-use-after-free
// read of st->loop in ChannelSelectTimerCb).
struct ChannelSelectCase {
  Object *chan;
  bool isSend;
  bool consumed;
  Slot sendValue;
};
struct ChannelSelectState {
  // One registration per case. chanObj is GcRef-pinned for the park (the
  // payload's chanData must outlive every teardown path, including a kill
  // while the parking frame's operand stack is already being discarded);
  // the pin drops at deregistration.
  struct Registration {
    Object *chanObj;
    bool isSend;
  };
  VM *vm;
  HeapFrame *hf;
  void *loop;
  bool hasDeadline{false};
  std::chrono::steady_clock::time_point deadline{};
  void *timer;
  std::vector<Registration> registrations;
  std::mutex mu;
  bool dead{false};  // set under mu right before delete; a callback seeing it no-ops
};

static void ChannelSelectTimerCb(void *ctx, int, uint32_t) {
  auto *st = static_cast<ChannelSelectState *>(ctx);
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] sel-timer-fire st=%p hf=%p id=%llu dead=%d hasTimer=%d\n", (void *)st,
                 (void *)st->hf, (unsigned long long)(st->hf != nullptr ? st->hf->logCoroId : 0), st->dead ? 1 : 0,
                 st->timer != nullptr ? 1 : 0);
  }
  VM *vm = nullptr;
  HeapFrame *hf = nullptr;
  void *loop = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    if (st->dead) {
      // The selecting coroutine's runner already disposed the state: the
      // timer fired concurrently with a channel-side completion. Touch
      // nothing - the delete may proceed the moment this lock is released.
      return;
    }
    // Copy the wake targets under the lock; the wake below runs without it
    // (CoroUnblock may transitively let the woken coroutine's runner reach
    // the delete handshake - holding mu across it would serialize that
    // behind this callback for no benefit, and touching st after the wake
    // would reopen the race).
    vm = st->vm;
    hf = st->hf;
    loop = st->loop;
  }
  if (vm != nullptr && hf != nullptr) {
    vm->CoroUnblock(hf, nullptr);
  }
  // Wake the blocking pump: without this, RunEventLoop keeps waiting on the
  // (now empty) epoll set and the woken coroutine never gets dispatched.
  if (loop != nullptr) {
    lang::StopEventLoop(static_cast<lang::EventLoop *>(loop));
  }
}

// Hand the oldest orphan-queued value to an unconsumed parked receiver,
// repeating while both exist (a parked receiver predates every orphan: it
// parked only when the buffer and the orphan queue were dry, so the queue's
// front is exactly what it must receive next). The value's pin moves with
// the Slot copy into the waiter entry. Caller holds data->mu.
static void ChannelDispatchOrphans(VM *vm, ChannelData *data) {
  while (!data->orphanQueue.empty()) {
    ChannelRecvWaiter *target = nullptr;
    for (auto &w : data->recvWaiters) {
      if (!w.consumed) {
        target = &w;
        break;
      }
    }
    if (target == nullptr) {
      return;
    }
    target->value = data->orphanQueue.front().second;
    target->hasValue = true;
    target->consumed = true;
    target->deliverSeq = data->orphanQueue.front().first;
    data->orphanQueue.pop_front();
    if (target->hf != nullptr && vm != nullptr) {
      vm->CoroUnblock(target->hf, nullptr);
    }
  }
}

// Re-queue a rendezvous value whose receiving select was torn down (or
// committed another case) before its coroutine resumed: the sending peer's
// operation already completed, so the value must stay receivable. The value
// joins the delivery-ordered orphan queue (`seq` is the delivery sequence it
// was handed out with), which recv drains before the buffer - a re-queued
// value is older than everything buffered after it. An unconsumed parked
// receiver (it predates the orphan) takes the oldest value immediately.
// The value's pin moves to the new owner. Caller holds data->mu.
static void ChannelRequeueOrphanValue(VM *vm, ChannelData *data, const Slot &value, uint64_t seq) {
  auto it = data->orphanQueue.begin();
  while (it != data->orphanQueue.end() && it->first < seq) {
    ++it;
  }
  data->orphanQueue.insert(it, std::make_pair(seq, value));
  ChannelDispatchOrphans(vm, data);
}

// Remove every waiter entry the parked select registered and drop the
// per-registration channel pins, applying the value-ownership contract per
// entry state: an unconsumed or close-consumed send entry still owns its
// value's pin (the abandoned send's value dies with the select); a
// receiver-consumed send handoff moved the pin with the value; a
// handoff-consumed recv entry (hasValue) carries a value whose sending peer
// already completed - ChannelRequeueOrphanValue keeps it receivable. Runs
// under each channel's mutex, one channel at a time (no nesting across
// channels - same discipline as the readiness scan).
static void ChannelSelectDeregisterAll(VM *vm, ChannelSelectState *st) {
  for (const auto &reg : st->registrations) {
    ChannelData *data = reg.chanObj->chanData;
    {
      std::lock_guard<std::mutex> lock(data->mu);
      // Both waiter queues drain with a scan-break-rescan loop instead of
      // the erase-returned-iterator pattern: the iterator is never held
      // across an erase, so no erase invalidation subtlety ( libc++ list
      // node frees under ASan) can reach the next dereference. The lists
      // hold at most a handful of entries per select, so the rescan cost
      // is negligible.
      bool removed = true;
      while (removed) {
        removed = false;
        for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end(); ++it) {
          if (it->hf != st->hf) {
            continue;
          }
          if (!it->consumed || it->closedWake) {
            ChannelUnpin(it->value);
          }
          data->sendWaiters.erase(it);
          removed = true;
          break;
        }
      }
      removed = true;
      while (removed) {
        removed = false;
        for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end(); ++it) {
          if (it->hf != st->hf) {
            continue;
          }
          if (it->hasValue) {
            Slot value = it->value;
            uint64_t seq = it->deliverSeq;
            it->value = Slot::Void();
            it->hasValue = false;
            data->recvWaiters.erase(it);
            ChannelRequeueOrphanValue(vm, data, value, seq);
          } else {
            data->recvWaiters.erase(it);
          }
          removed = true;
          break;
        }
      }
    }
    GcUnref(reinterpret_cast<GcHeader *>(reg.chanObj));
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] sel-dereg chan=%p\n", (void *)reg.chanObj);
    }
  }
  st->registrations.clear();
}

void VM::ChannelSelectTeardown(HeapFrame *hf) {
  if (hf == nullptr || hf->selectState == nullptr) {
    return;
  }
  auto *st = static_cast<ChannelSelectState *>(hf->selectState);
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] sel-teardown hf=%p id=%llu st=%p hasTimer=%d\n", (void *)hf,
                 (unsigned long long)hf->logCoroId, (void *)st, st->timer != nullptr ? 1 : 0);
  }
  // Clear the frame field first so no fresh resume interpretation can pick
  // the state up, then claim it through the delete handshake (a deadline
  // timer may be firing on the event loop thread right now, and a resumed
  // re-register may be moving the registrations out concurrently - the
  // claim decides who owns the deregistration, the timer cancel and the
  // delete). A concurrent disarmer that marked dead first owns everything:
  // touching the state here would iterate its already-moved-out vector and
  // drop the channel pins a second time.
  hf->selectState = nullptr;
  bool claimed = false;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    claimed = !st->dead;
    st->dead = true;
  }
  if (!claimed) {
    return;
  }
  // Remove the waiter entries before the state dies: a registered entry
  // whose hf points at this frame must not survive it (a later peer handoff
  // would CoroUnblock freed memory), and a landed-but-uncommitted handoff's
  // value must be re-queued.
  ChannelSelectDeregisterAll(this, st);
  if (st->timer != nullptr && eventLoop_ != nullptr) {
    LangEventLoopDelTimer(eventLoop_, st->timer);
  }
  delete st;
}

// Removes hf's waiter entries from the channel it parked on (cancellation /
// abandonment cleanup). Unpins any queued send value.
void VM::ChannelDetachParked(HeapFrame *hf) {
  if (hf == nullptr || hf->parkedChannel == nullptr) {
    return;
  }
  auto *data = static_cast<ChannelData *>(hf->parkedChannel);
  hf->parkedChannel = nullptr;
  // Under the channel mutex: parallel-runtime channel ops mutate the waiter
  // lists under it, and an unlocked erase here could race a concurrent
  // send/recv/close mid-iteration.
  std::lock_guard<std::mutex> lock(data->mu);
  for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end();) {
    if (it->hf == hf) {
      // A close-consumed entry dropped its value: unpin it here too (the
      // re-dispatch that would have unpinned it never runs).
      if (!it->consumed || it->closedWake) {
        ChannelUnpin(it->value);
      }
      it = data->sendWaiters.erase(it);
    } else {
      ++it;
    }
  }
  bool removed = true;
  while (removed) {
    removed = false;
    for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end(); ++it) {
      if (it->hf != hf) {
        continue;
      }
      if (it->hasValue) {
        // A handed-off value's sending peer already completed: the value
        // must stay receivable. Requeue it by its delivery sequence (the
        // same contract the select teardown applies) instead of destroying
        // it - the no-loss contract says a cancelled receiver must not eat
        // a delivered value. The requeue dispatches to other parked
        // receivers under the same lock, so the scan breaks and rescans
        // instead of holding the iterator across the mutation.
        Slot value = it->value;
        uint64_t seq = it->deliverSeq;
        it->value = Slot::Void();
        it->hasValue = false;
        data->recvWaiters.erase(it);
        ChannelRequeueOrphanValue(this, data, value, seq);
      } else {
        data->recvWaiters.erase(it);
      }
      removed = true;
      break;
    }
  }
}

namespace {

// RAII temporary root for a Slot's heap payload (same contract as
// GcCollector::TempRootGuard): roots the GcHeader behind pointer-typed
// slots for the guarded scope; raw pointer/tensor/misc slots root nothing.
// Needed wherever a popped or handed-off channel value is held in C++
// locals across an allocation window - SweepPhase frees unmarked
// non-string objects regardless of refcount, so refcount protection alone
// does not keep an object alive across a barrier collect.
class SlotTempRoot {
 public:
  explicit SlotTempRoot(const Slot &s) : h_(Extract(s)) {
    if (h_ != nullptr) {
      GcCollector::instance().AddTempRoot(h_);
    }
  }
  ~SlotTempRoot() {
    if (h_ != nullptr) {
      GcCollector::instance().RemoveTempRoot(h_);
    }
  }
  SlotTempRoot(const SlotTempRoot &) = delete;
  SlotTempRoot &operator=(const SlotTempRoot &) = delete;

 private:
  static GcHeader *Extract(const Slot &s) {
    switch (s.Type()) {
      case SlotFunction:
      case SlotGraph:
      case SlotClass:
      case SlotModule:
      case SlotObject:
      case SlotString:
      case SlotBytes:
      case SlotTypeType:
      case SlotCoro:
      case SlotNativeFunc:
      case SlotException:
        return reinterpret_cast<GcHeader *>(s.GetPtr());
      default:
        return nullptr;
    }
  }
  GcHeader *h_;
};

}  // namespace

Slot VM::HandleChannelMethod(Object *chan, const std::string &method, const SlotArgsView &args, bool *parked) {
  ChannelData *data = chan->chanData;
  if (data == nullptr) {
    throw TypeError("invalid channel object", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  *parked = false;
  // Parallel-safe: guards buffer/waiters/closed. A parked send/recv RETURNS
  // (releasing the lock); its resume re-enters and re-checks state.
  std::lock_guard<std::mutex> dataLock(data->mu);
  HeapFrame *self = E().currentCoro_;

  // Remove-and-return the caller's own waiter entry (nullptr when absent).
  auto takeSendEntry = [data](HeapFrame *hf) -> ChannelSendWaiter * {
    for (auto &w : data->sendWaiters) {
      if (w.hf == hf) {
        return &w;
      }
    }
    return nullptr;
  };
  auto takeRecvEntry = [data](HeapFrame *hf) -> ChannelRecvWaiter * {
    for (auto &w : data->recvWaiters) {
      if (w.hf == hf) {
        return &w;
      }
    }
    return nullptr;
  };
  auto eraseIf = [](auto &container, HeapFrame *hf) {
    container.erase(std::remove_if(container.begin(), container.end(), [hf](const auto &w) { return w.hf == hf; }),
                    container.end());
  };

  if (method == "send") {
    if (args.size() != 1) {
      throw TypeError("send(value) requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    // Re-dispatch of a parked send: consumed means a receiver (or close)
    // finished the handoff - clean up and return. Not consumed means the
    // entry is still queued: re-park. A close-consumed entry throws
    // ChannelClosedError (the value was dropped, not delivered).
    if (self != nullptr) {
      if (ChannelSendWaiter *mine = takeSendEntry(self)) {
        if (mine->consumed) {
          const bool closedByClose = mine->closedWake;
          ChannelUnpin(mine->value);
          eraseIf(data->sendWaiters, self);
          self->parkedChannel = nullptr;
          if (closedByClose) {
            throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                                     GetCurrentColLen());
          }
          return Slot::Void();
        }
        try {
          CoroBlock(self);
        } catch (...) {
          // CoroBlock refused (nested-native block): unwind the registration
          // inline - data->mu is held here and the detach helpers would
          // re-lock it (std::mutex is not recursive). The entry's pin stays
          // with it only when consumed; an unconsumed entry's value is ours
          // to unpin.
          self->parkedChannel = nullptr;
          for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end(); ++it) {
            if (it->hf == self) {
              if (!it->consumed) {
                ChannelUnpin(it->value);
              }
              data->sendWaiters.erase(it);
              break;
            }
          }
          throw;
        }
        *parked = true;
        return Slot::Void();
      }
    }
    if (data->closed) {
      throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
    }
    ChannelRecvWaiter *target = nullptr;
    for (auto &w : data->recvWaiters) {
      if (!w.consumed) {
        target = &w;
        break;
      }
    }
    // A rendezvous handoff delivers the new value straight to a registered
    // receiver, so it is only in order while nothing older is still queued
    // on the channel: a buffered value (or a re-queued orphan) predates this
    // send and must reach a receiver first. With older values present the
    // send takes the buffer or parks like every other send, and a waiting
    // receiver is woken to rescan the channel in order.
    const bool handoffInOrder = target != nullptr && data->buffer.empty() && data->orphanQueue.empty();
    if (handoffInOrder) {
      // Rendezvous handoff: complete the parked receiver directly. The entry
      // stays queued (consumed) so the receiver's re-dispatch recognizes it;
      // later senders skip it.
      target->value = args[0];
      ChannelPin(target->value);
      target->hasValue = true;
      target->consumed = true;
      target->deliverSeq = ++data->deliverSeq;
      if (target->hf != nullptr) {
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] ch-send-handoff sender=%p id=%llu -> receiver=%p id=%llu\n", (void *)self,
                       (unsigned long long)(self != nullptr ? self->logCoroId : 0), (void *)target->hf,
                       (unsigned long long)target->hf->logCoroId);
        }
        CoroUnblock(target->hf, nullptr);
      }
      return Slot::Void();
    }
    if (data->buffer.size() < data->cap) {
      ChannelPin(args[0]);
      data->buffer.push_back(args[0]);
      if (target != nullptr && target->hf != nullptr) {
        // Older values were queued ahead, so the receiver was not handed the
        // value directly: wake it to drain the channel in order.
        CoroUnblock(target->hf, nullptr);
      }
      return Slot::Void();
    }
    if (self == nullptr) {
      throw RuntimeError("channel send would block the main coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    ChannelSendWaiter w{self, args[0], false};
    ChannelPin(w.value);
    data->sendWaiters.push_back(w);
    self->parkedChannel = data;
    try {
      CoroBlock(self);
    } catch (...) {
      // CoroBlock refused (nested-native block): unwind the registration
      // inline (data->mu held) with the pinned value.
      self->parkedChannel = nullptr;
      for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end(); ++it) {
        if (it->hf == self) {
          ChannelUnpin(it->value);
          data->sendWaiters.erase(it);
          break;
        }
      }
      throw;
    }
    *parked = true;
    return Slot::Void();
  }

  if (method == "recv" || method == "tryRecv") {
    const bool tryForm = (method == "tryRecv");
    if (self != nullptr) {
      if (ChannelRecvWaiter *mine = takeRecvEntry(self)) {
        if (mine->consumed) {
          if (mine->hasValue) {
            Slot value = mine->value;
            ChannelUnpin(value);
            // Root the delivered value across the GcNew windows below: the
            // pin just dropped, so a fresh payload's refcount may now be 0
            // (the sender's frame slot already moved on) and a collect in
            // either window would free it before it reaches the pair.
            SlotTempRoot valueRoot(value);
            eraseIf(data->recvWaiters, self);
            self->parkedChannel = nullptr;
            if (tryForm) {
              List *pair = GcNew<List>();
              GcCollector::TempRootGuard pairGuard5(reinterpret_cast<GcHeader *>(pair));
              pair->intMode = false;
              Object *pairObj = GcNew<Object>();
              GcRef(reinterpret_cast<GcHeader *>(pairObj));
              pairObj->className = "list";
              pairObj->classCodeIndex = 0;
              pairObj->SetListData(pair);
              pair->elements.push_back(value);
              pair->elements.push_back(Slot::Bool(true));
              Slot r = Slot::MakeObject(pairObj);
              GcUnref(reinterpret_cast<GcHeader *>(pairObj));
              return r;
            }
            return value;
          }
          // Woken by close() without a value: fall through to the fresh
          // logic, which drains the buffer first and then throws.
          eraseIf(data->recvWaiters, self);
          self->parkedChannel = nullptr;
        } else {
          // Woken without a value: a sender found older values queued ahead
          // and left the value on the channel. Drop the stale registration
          // and evaluate the channel again below (it drains the orphan
          // queue and the buffer first, then parks afresh if still empty).
          eraseIf(data->recvWaiters, self);
          self->parkedChannel = nullptr;
        }
      }
    }
    if (!data->orphanQueue.empty()) {
      // Values re-queued by torn-down selects precede the buffer: each one
      // was delivered before anything currently buffered was sent. Popping
      // the queue frees no buffer capacity, so there is no FIFO refill on
      // this branch.
      Slot value = data->orphanQueue.front().second;
      data->orphanQueue.pop_front();
      ChannelUnpin(value);
      // Root across the GcNew windows of the try-pair below - same
      // fresh-payload hazard as the buffer drain (the pin just dropped; the
      // refcount may be 0).
      SlotTempRoot valueRoot(value);
      if (tryForm) {
        List *pair = GcNew<List>();
        GcCollector::TempRootGuard pairGuard5(reinterpret_cast<GcHeader *>(pair));
        pair->intMode = false;
        Object *pairObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(pairObj));
        pairObj->className = "list";
        pairObj->classCodeIndex = 0;
        pairObj->SetListData(pair);
        pair->elements.push_back(value);
        pair->elements.push_back(Slot::Bool(true));
        Slot r = Slot::MakeObject(pairObj);
        GcUnref(reinterpret_cast<GcHeader *>(pairObj));
        return r;
      }
      return value;
    }
    if (!data->buffer.empty()) {
      Slot value = data->buffer.front();
      data->buffer.pop_front();
      ChannelUnpin(value);
      // Root across the FIFO refill wake and the GcNew windows of the
      // try-pair below - same fresh-payload hazard as the rendezvous
      // resume above (the pin just dropped; the refcount may be 0).
      SlotTempRoot valueRoot(value);
      // FIFO refill: move the oldest parked sender's value into the freed
      // slot. The sender parked only when the buffer was full, so its value
      // precedes every later send in order (strict FIFO is preserved), and
      // eager transfer means fast producers can never keep the buffer topped
      // up forever - parked senders starve and their joins hang (the
      // spawn-chain livelock). Pin ownership moves with the slot; the
      // sender's consumed-cleanup then sees a Void value and skips Unpin.
      ChannelSendWaiter *oldest = nullptr;
      for (auto &w : data->sendWaiters) {
        if (!w.consumed) {
          oldest = &w;
          break;
        }
      }
      if (oldest != nullptr && data->buffer.size() < data->cap) {
        data->buffer.push_back(oldest->value);
        oldest->value = Slot::Void();
        oldest->consumed = true;
        if (oldest->hf != nullptr) {
          if (CoroTraceEnabled()) {
            std::fprintf(stderr, "[COROTRACE] ch-buffer-refill receiver=%p id=%llu -> sender=%p id=%llu\n",
                         (void *)self, (unsigned long long)(self != nullptr ? self->logCoroId : 0), (void *)oldest->hf,
                         (unsigned long long)oldest->hf->logCoroId);
          }
          CoroUnblock(oldest->hf, nullptr);
        }
      }
      if (tryForm) {
        List *pair = GcNew<List>();
        GcCollector::TempRootGuard pairGuard4(reinterpret_cast<GcHeader *>(pair));
        pair->intMode = false;
        Object *pairObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(pairObj));
        pairObj->className = "list";
        pairObj->classCodeIndex = 0;
        pairObj->SetListData(pair);
        pair->elements.push_back(value);
        pair->elements.push_back(Slot::Bool(true));
        Slot r = Slot::MakeObject(pairObj);
        GcUnref(reinterpret_cast<GcHeader *>(pairObj));
        return r;
      }
      return value;
    }
    // Rendezvous: complete the first parked sender without queueing.
    ChannelSendWaiter *sender = nullptr;
    for (auto &w : data->sendWaiters) {
      if (!w.consumed) {
        sender = &w;
        break;
      }
    }
    if (sender != nullptr) {
      Slot value = sender->value;
      // Pin ownership moves with the copied slot: neutralize the entry so
      // the sender's consumed-cleanup sees a Void value and skips its Unpin
      // (same contract as the buffer-refill path below).
      sender->value = Slot::Void();
      sender->consumed = true;
      ChannelUnpin(value);
      // Root across the wake and the GcNew windows of the try-pair below -
      // same fresh-payload hazard as the rendezvous resume above.
      SlotTempRoot valueRoot(value);
      if (sender->hf != nullptr) {
        CoroUnblock(sender->hf, nullptr);
      }
      if (tryForm) {
        List *pair = GcNew<List>();
        GcCollector::TempRootGuard pairGuard3(reinterpret_cast<GcHeader *>(pair));
        pair->intMode = false;
        Object *pairObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(pairObj));
        pairObj->className = "list";
        pairObj->classCodeIndex = 0;
        pairObj->SetListData(pair);
        pair->elements.push_back(value);
        pair->elements.push_back(Slot::Bool(true));
        Slot r = Slot::MakeObject(pairObj);
        GcUnref(reinterpret_cast<GcHeader *>(pairObj));
        return r;
      }
      return value;
    }
    if (tryForm) {
      List *pair = GcNew<List>();
      GcCollector::TempRootGuard pairGuard2(reinterpret_cast<GcHeader *>(pair));
      pair->intMode = false;
      Object *pairObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(pairObj));
      pairObj->className = "list";
      pairObj->classCodeIndex = 0;
      pairObj->SetListData(pair);
      pair->elements.push_back(Slot::Void());
      pair->elements.push_back(Slot::Bool(false));
      Slot r = Slot::MakeObject(pairObj);
      GcUnref(reinterpret_cast<GcHeader *>(pairObj));
      return r;
    }
    if (data->closed) {
      throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
    }
    if (self == nullptr) {
      throw RuntimeError("channel recv would block the main coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    ChannelRecvWaiter w{self, false, Slot(), false};
    data->recvWaiters.push_back(w);
    self->parkedChannel = data;
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] ch-recv-park hf=%p id=%llu waiters=%zu senders=%zu buf=%zu\n", (void *)self,
                   (unsigned long long)self->logCoroId, data->recvWaiters.size(), data->sendWaiters.size(),
                   data->buffer.size());
    }
    try {
      CoroBlock(self);
    } catch (...) {
      // CoroBlock refused (nested-native block): unwind the registration
      // inline (data->mu held) - see the send park.
      self->parkedChannel = nullptr;
      for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end(); ++it) {
        if (it->hf == self) {
          if (it->hasValue) {
            ChannelUnpin(it->value);
          }
          data->recvWaiters.erase(it);
          break;
        }
      }
      throw;
    }
    *parked = true;
    return Slot::Void();
  }

  if (method == "close") {
    if (!data->closed) {
      data->closed = true;
      // Senders: their operation can never complete - mark consumed with
      // the closedWake marker so the re-dispatched send throws
      // ChannelClosedError (the value is dropped, not delivered). Entries
      // already consumed by a receiver keep their handoff state. Orphan
      // queue values stay receivable like the buffer: the recv path drains
      // both before throwing.
      for (auto &w : data->sendWaiters) {
        if (w.consumed) {
          continue;
        }
        w.consumed = true;
        w.closedWake = true;
        if (w.hf == nullptr) {
          ChannelUnpin(w.value);
          w.value = Slot::Void();
          continue;
        }
        CoroUnblock(w.hf, nullptr);
      }
      // Receivers: fall through to the fresh logic on re-dispatch, which
      // drains the remaining buffer before throwing. Entries already
      // consumed with a delivered value keep it (the re-dispatch returns
      // the value; the close is observed on the NEXT recv).
      for (auto &w : data->recvWaiters) {
        if (w.consumed) {
          continue;
        }
        w.consumed = true;
        w.hasValue = false;
        if (w.hf != nullptr) {
          CoroUnblock(w.hf, nullptr);
        }
      }
    }
    return Slot::Void();
  }

  if (method == "len") {
    // Orphan-queued values are immediately receivable and count like
    // buffered ones; a torn-down select can push the total above cap until
    // its value is consumed.
    return Slot::Int(static_cast<int64_t>(data->buffer.size() + data->orphanQueue.size()));
  }

  if (method == "closed") {
    return Slot::Bool(data->closed);
  }

  throw AttributeError("channel has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

Slot VM::IntrinsicChannelSelect(const SlotArgsView &args) {
  // Rendezvous select: scan the cases in order; if none is ready, register
  // a waiter entry on every case channel and park. Completing peers hand
  // off through the registered entries and CoroUnblock the selecting
  // coroutine directly - no poll timer exists. A deadline parks one timer
  // at the true remaining time.
  HeapFrame *self = E().currentCoro_;
  if (args.size() < 1 || args.size() > 2) {
    throw TypeError("channelSelect(cases[, timeoutMs]) requires 1 or 2 arguments", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const Slot &casesSlot = args[0];
  if (!casesSlot.IsObject() || casesSlot.GetObject()->listData == nullptr) {
    throw TypeError("channelSelect requires a list of cases", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  List *casesList = casesSlot.GetObject()->listData;
  // an empty cases list is a TypeError, and a pure-int list
  // (intMode) keeps its items out of `elements` - without the flush,
  // `channelSelect([42])` degenerated to an empty scan and parked forever
  // with no possible waker.
  casesList->FlushIntElements();
  if (casesList->elements.empty()) {
    throw TypeError("channelSelect requires a non-empty list of cases", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  std::chrono::steady_clock::time_point deadline{};
  bool hasDeadline = false;
  const bool resumed = self != nullptr && self->selectState != nullptr;
  if (resumed) {
    auto *st0 = static_cast<ChannelSelectState *>(self->selectState);
    // The wake may have come from a channel-side completion while the
    // deadline timer is firing on the event loop thread RIGHT NOW: read the
    // resume parameters under the same handshake mutex the callback takes.
    std::lock_guard<std::mutex> lock(st0->mu);
    hasDeadline = st0->hasDeadline;
    deadline = st0->deadline;
  } else if (args.size() == 2) {
    const Slot &msSlot = args[1];
    if (!msSlot.IsInt()) {
      throw TypeError("timeout must be an int number of milliseconds", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const int64_t ms = msSlot.GetInt();
    if (ms < 0) {
      throw ValueError("timeout must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    deadline = TimeoutNow() + std::chrono::milliseconds(ms);
    hasDeadline = true;
  }

  // returnPair roots the popped value across BOTH GcNew windows via the
  // file-scope SlotTempRoot above.
  auto returnPair = [](int64_t idx, const Slot &value) {
    // The value was popped from the channel buffer or a rendezvous entry:
    // nothing in the GC roots references it until it lands in the pair's
    // elements, and only its refcount protects it in between - which
    // SweepPhase ignores for non-string objects. Root it across BOTH GcNew
    // windows below; a collect that lands in either would free it and hand
    // the caller a dangling slot (the downstream writer of stale slab
    // writes). pairObj gets the same guard per the list-intrinsic pattern.
    SlotTempRoot valueRoot(value);
    List *pair = GcNew<List>();
    GcCollector::TempRootGuard pairGuard(reinterpret_cast<GcHeader *>(pair));
    pair->intMode = false;
    Object *pairObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(pairObj));
    GcCollector::TempRootGuard pairObjGuard(reinterpret_cast<GcHeader *>(pairObj));
    pairObj->className = "list";
    pairObj->classCodeIndex = 0;
    pairObj->SetListData(pair);
    pair->elements.push_back(Slot::Int(idx));
    pair->elements.push_back(value);
    Slot r = Slot::MakeObject(pairObj);
    GcUnref(reinterpret_cast<GcHeader *>(pairObj));
    // The pair's last refcount hold now lives in `r` - a C++ local invisible
    // to the mark phase. A safepoint arrival before the value lands on the
    // operand stack graded it unmarked (grace, then collect) and the caller
    // read a freed pair. Keep it rooted until the next instruction boundary
    // drains the deferral (after InstCallIntrin moved it onto the stack).
    GcCollector::instance().DeferTempRootRelease(reinterpret_cast<GcHeader *>(pairObj));
    return r;
  };

  // Parse cases: [channel, "recv"] or [channel, "send", value].
  std::vector<ChannelSelectCase> parsed;
  parsed.reserve(casesList->elements.size());
  for (const auto &caseSlot : casesList->elements) {
    if (!caseSlot.IsObject() || caseSlot.GetObject()->listData == nullptr ||
        caseSlot.GetObject()->listData->elements.size() < 2) {
      throw TypeError("each case must be [channel, 'recv'] or [channel, 'send', value]", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    List *c = caseSlot.GetObject()->listData;
    Object *chanObj = nullptr;
    if (c->elements[0].IsObject()) {
      Object *maybe = static_cast<Object *>(c->elements[0].GetPtr());
      if (maybe != nullptr && maybe->chanData != nullptr) {
        chanObj = maybe;
      }
    }
    if (chanObj == nullptr) {
      throw TypeError("case channel must be a channel object", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const Slot &kindSlot = c->elements[1];
    if (!kindSlot.IsString()) {
      throw TypeError("case kind must be 'recv' or 'send'", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const std::string kind = kindSlot.GetString()->c_str();
    if (kind == "recv") {
      parsed.push_back(ChannelSelectCase{chanObj, false, false, Slot()});
    } else if (kind == "send") {
      if (c->elements.size() < 3) {
        throw TypeError("send cases require a value: [channel, 'send', value]", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      parsed.push_back(ChannelSelectCase{chanObj, true, false, c->elements[2]});
    } else {
      throw TypeError("case kind must be 'recv' or 'send'", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
  }

  auto performRecv = [&](ChannelData *data) -> Slot {
    if (!data->orphanQueue.empty()) {
      // Orphans precede the buffer (see the recv main path); popping the
      // queue frees no buffer capacity, so there is no FIFO refill here.
      Slot value = data->orphanQueue.front().second;
      data->orphanQueue.pop_front();
      ChannelUnpin(value);
      return value;
    }
    if (!data->buffer.empty()) {
      Slot value = data->buffer.front();
      data->buffer.pop_front();
      ChannelUnpin(value);
      // FIFO refill, same contract as the recv main path: the oldest parked
      // sender's value moves into the freed slot so later sends cannot jump
      // the queue (a parked sender precedes every send issued after it
      // parked - without the refill, sustained traffic starves it forever).
      // Pin ownership moves with the slot; the sender's consumed-cleanup
      // sees a Void value and skips Unpin.
      ChannelSendWaiter *oldest = nullptr;
      for (auto &w : data->sendWaiters) {
        if (!w.consumed) {
          oldest = &w;
          break;
        }
      }
      if (oldest != nullptr && data->buffer.size() < data->cap) {
        data->buffer.push_back(oldest->value);
        oldest->value = Slot::Void();
        oldest->consumed = true;
        if (oldest->hf != nullptr) {
          CoroUnblock(oldest->hf, nullptr);
        }
      }
      return value;
    }
    for (auto &w : data->sendWaiters) {
      // Skip self-owned entries: the select must not rendezvous with its
      // own registered send case on the same channel.
      if (!w.consumed && w.hf != self) {
        Slot value = w.value;
        // Same neutralization as the recv rendezvous: the pin moves with
        // the copied slot and the sender's resume must not Unpin twice.
        w.value = Slot::Void();
        w.consumed = true;
        ChannelUnpin(value);
        if (w.hf != nullptr) {
          if (CoroTraceEnabled()) {
            std::fprintf(stderr, "[COROTRACE] ch-sel-handoff self=%p sid=%llu -> sender=%p wid=%llu\n", (void *)self,
                         (unsigned long long)(self != nullptr ? self->logCoroId : 0), (void *)w.hf,
                         (unsigned long long)w.hf->logCoroId);
          }
          CoroUnblock(w.hf, nullptr);
        }
        return value;
      }
    }
    return Slot();
  };

  // Level-triggered readiness scan (case order decides ties). Self-owned
  // waiter entries never count as readiness - a select cannot rendezvous
  // with its own cases ([ch,"recv"],[ch,"send",v] on one channel needs a
  // third party or buffer room). Every completion return below runs the
  // state teardown first: it deregisters the entries, drops the channel
  // pins, cancels the deadline timer (whose callback dereferences the
  // state) and frees the state.
  self = E().currentCoro_;

  // Delete handshake (see ChannelSelectState::mu): claim the state under the
  // lock - a concurrent disarmer (the kill/abandonment teardown, or the
  // resumed re-register's move-out) marks dead under the same mutex and owns
  // the deregistration, the timer cancel and the delete. Two disarmers must
  // never both walk the registrations: the second one iterates a vector the
  // first one moved out (the container-overflow read) and drops the channel
  // pins twice.
  auto teardownState = [&]() {
    if (self == nullptr || self->selectState == nullptr) {
      // Non-coroutine context (embedder RunFunction): no park state exists.
      return;
    }
    auto *oldState = static_cast<ChannelSelectState *>(self->selectState);
    self->selectState = nullptr;
    bool claimed = false;
    {
      std::lock_guard<std::mutex> lock(oldState->mu);
      claimed = !oldState->dead;
      oldState->dead = true;
    }
    if (!claimed) {
      // The concurrent disarmer owns the deregistration and the delete.
      return;
    }
    ChannelSelectDeregisterAll(this, oldState);
    if (oldState->timer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, oldState->timer);
    }
    delete oldState;
  };

  // Commit a consumed registered entry (a completing peer landed a handoff
  // on the select's own waiter entry). Precedence: OUTBOUND first - a
  // consumed send entry means a receiver completed the select's own send,
  // and under the polling model that commit always won the race (the send
  // case completed at the scan, before any inbound reply could land), so it
  // keeps that precedence; a landed inbound recv value is re-queued by the
  // teardown instead of stealing the commit. Everything else follows case
  // order: a close wake on a send case throws when its case-order turn
  // arrives (same observable as the polling scan reaching the closed case).
  // Returns 0 when no entry is consumed, 1 when a case committed
  // (*outIdx/*outValue; teardown already ran), 2 when a send case's
  // close-wake committed (the caller throws ChannelClosedError). A
  // close-consumed recv entry is erased and reported as 0: the scan below
  // re-runs the fresh logic, which drains the buffer first and then throws
  // ChannelClosedError (same contract as a directly parked recv woken by
  // close).
  auto commitConsumed = [&](int64_t *outIdx, Slot *outValue) -> int {
    if (self == nullptr || self->selectState == nullptr) {
      return 0;
    }
    // Outbound pass: consumed send entries (receiver handoff, not close).
    for (size_t i = 0; i < parsed.size(); ++i) {
      const ChannelSelectCase &c = parsed[i];
      if (!c.isSend) {
        continue;
      }
      ChannelData *data = c.chan->chanData;
      bool committed = false;
      {
        std::lock_guard<std::mutex> caseLock(data->mu);
        for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end(); ++it) {
          if (it->hf != self || !it->consumed || it->closedWake) {
            continue;
          }
          // A receiver handoff moved the pin with the value (Void here).
          ChannelUnpin(it->value);
          data->sendWaiters.erase(it);
          committed = true;
          break;
        }
      }
      if (committed) {
        teardownState();
        *outIdx = static_cast<int64_t>(i);
        *outValue = Slot::Void();
        return 1;
      }
    }
    // Inbound + close wakes, in case order.
    for (size_t i = 0; i < parsed.size(); ++i) {
      ChannelSelectCase &c = parsed[i];
      ChannelData *data = c.chan->chanData;
      int verdict = 0;
      int64_t commitIdx = -1;
      Slot value;
      {
        std::lock_guard<std::mutex> caseLock(data->mu);
        if (!c.isSend) {
          for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end(); ++it) {
            if (it->hf != self || !it->consumed) {
              continue;
            }
            if (!it->hasValue) {
              // Close wake: erase and let the scan drain-then-throw.
              data->recvWaiters.erase(it);
              break;
            }
            // Pin ownership moves with the copied value: the entry is
            // erased un-unpinned and the value is unpinned here, with
            // returnPair's temp root covering the pair construction (same
            // contract as the direct-recv resume). The unpin below is the
            // mirrored half of the direct-recv resume's ChannelUnpin -
            // without it every select-received value keeps a permanent +1.
            value = it->value;
            it->value = Slot::Void();
            ChannelUnpin(value);
            data->recvWaiters.erase(it);
            verdict = 1;
            commitIdx = static_cast<int64_t>(i);
            break;
          }
        } else {
          for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end(); ++it) {
            if (it->hf != self || !it->consumed) {
              continue;
            }
            const bool closedByClose = it->closedWake;
            // A close wake still owns the value's pin; a receiver handoff
            // moved it with the value (Void here).
            ChannelUnpin(it->value);
            data->sendWaiters.erase(it);
            if (closedByClose) {
              verdict = 2;
            } else {
              verdict = 1;
              commitIdx = static_cast<int64_t>(i);
              value = Slot::Void();
            }
            break;
          }
        }
      }
      if (verdict != 0) {
        teardownState();
        if (verdict == 1) {
          *outIdx = commitIdx;
          *outValue = value;
        }
        return verdict;
      }
    }
    return 0;
  };

  // Takes a handoff that landed on the selecting coroutine's own recv entry
  // of this channel. Caller holds data->mu; the pin moves with the returned
  // slot.
  auto takeOwnLanded = [&](ChannelData *data, Slot &out) -> bool {
    for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end(); ++it) {
      if (it->hf != self || !it->consumed || !it->hasValue) {
        continue;
      }
      out = it->value;
      it->value = Slot::Void();
      ChannelUnpin(out);
      data->recvWaiters.erase(it);
      return true;
    }
    return false;
  };

  // Readiness scan (case order decides ties). Returns 0 = nothing ready,
  // 1 = case committed (*outIdx/*outValue; teardown already ran), 2 = closed
  // commit (teardown already ran; the caller throws ChannelClosedError).
  auto scanAndCommit = [&](int64_t *outIdx, Slot *outValue) -> int {
    for (size_t i = 0; i < parsed.size(); ++i) {
      ChannelSelectCase &c = parsed[i];
      ChannelData *data = c.chan->chanData;
      // Parallel-safe: check + consume one channel at a time (no nesting
      // across channels, so no lock-order cycle between two selects). The
      // lock scopes around the readiness check and the consume; teardown
      // runs after it - ChannelSelectDeregisterAll takes the channel
      // mutexes itself.
      int action = 0;  // 0 = next case, 1 = recv value ready, 2 = closed, 3 = send done
      Slot value;
      {
        std::lock_guard<std::mutex> caseLock(data->mu);
        // A handoff that landed on this select's own entry after the consumed
        // check is the channel's oldest value (a sender hands off only to an
        // empty channel): it wins over the buffer and the parked senders the
        // readiness scan would otherwise take first.
        const bool landed = !c.isSend && takeOwnLanded(data, value);
        bool closedNow = data->closed;
        bool ready = false;
        if (!c.isSend) {
          ready = landed || closedNow || !data->buffer.empty() || !data->orphanQueue.empty();
          if (!ready) {
            for (auto &w : data->sendWaiters) {
              if (!w.consumed && w.hf != self) {
                ready = true;
                break;
              }
            }
          }
        } else {
          // A send case on a CLOSED channel is always "ready" - it must
          // throw ChannelClosedError at the scan instead of parking until
          // the deadline (readiness used to depend on buffer space, so an
          // unbuffered closed channel silently timed out instead).
          if (closedNow) {
            ready = true;
          } else {
            bool hasReceiver = false;
            for (auto &w : data->recvWaiters) {
              if (!w.consumed && w.hf != self) {
                hasReceiver = true;
                break;
              }
            }
            ready = hasReceiver || data->buffer.size() < data->cap;
          }
        }
        if (!ready) {
          continue;
        }
        if (!c.isSend) {
          bool haveValue = landed || !data->buffer.empty() || !data->orphanQueue.empty();
          if (!haveValue) {
            for (auto &w : data->sendWaiters) {
              if (!w.consumed && w.hf != self) {
                haveValue = true;
                break;
              }
            }
          }
          if (haveValue) {
            action = 1;
            if (!landed) {
              value = performRecv(data);
            }
          } else {
            // Closed and drained.
            action = 2;
          }
        } else if (closedNow) {
          action = 2;
        } else {
          bool handedOff = false;
          for (auto &w : data->recvWaiters) {
            if (!w.consumed && w.hf != self) {
              w.value = c.sendValue;
              // The pin stays with the entry so the receiver's
              // consumed-cleanup drops it (same contract as the direct
              // send handoff); unpinning here would leave the receiver's
              // resume one unref short.
              ChannelPin(w.value);
              w.hasValue = true;
              w.consumed = true;
              w.deliverSeq = ++data->deliverSeq;
              if (w.hf != nullptr) {
                CoroUnblock(w.hf, nullptr);
              }
              handedOff = true;
              break;
            }
          }
          if (handedOff) {
            action = 3;
          } else if (data->closed) {
            // The channel closed while this send case was being executed
            // (or the ready flag above routed a closed send case here):
            // the value is not delivered and the sender must observe the
            // close.
            action = 2;
          } else {
            ChannelPin(c.sendValue);
            data->buffer.push_back(c.sendValue);
            action = 3;
          }
        }
      }
      if (action == 0) {
        continue;
      }
      if (action == 1) {
        teardownState();
        *outIdx = static_cast<int64_t>(i);
        *outValue = value;
        return 1;
      }
      if (action == 2) {
        teardownState();
        return 2;
      }
      teardownState();
      *outIdx = static_cast<int64_t>(i);
      *outValue = Slot::Void();
      return 1;
    }
    return 0;
  };

  // One check round: landed handoffs first (irrevocable - completion beats
  // the deadline), then the readiness scan. Returns the committed pair, or
  // Void when the round found nothing (the caller registers / parks).
  auto runRound = [&]() -> Slot {
    int64_t idx = -1;
    Slot value;
    int verdict = commitConsumed(&idx, &value);
    if (verdict == 0) {
      verdict = scanAndCommit(&idx, &value);
    }
    if (verdict == 1) {
      return returnPair(idx, value);
    }
    if (verdict == 2) {
      throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
    }
    return Slot::Void();
  };

  Slot round = runRound();
  if (!round.IsVoid()) {
    return round;
  }

  // Terminal deadline resolution: per case, under the channel mutex, either
  // report a peer's landed handoff (a consumed entry is an irrevocable
  // commit - reporting a timeout while the value crossed would make the
  // caller resend or undercount) or erase our not-yet-consumed entry so no
  // peer scan can consume it after this point. Consumption and this check
  // serialize on the same mutex, so the contract holds exactly: timeout
  // implies nothing was delivered, delivery implies the committed case.
  auto resolveDeadlineCases = [&]() -> Slot {
    for (size_t i = 0; i < parsed.size(); ++i) {
      ChannelSelectCase &c = parsed[i];
      ChannelData *data = c.chan->chanData;
      int verdict = 0;
      int64_t commitIdx = -1;
      Slot value;
      {
        std::lock_guard<std::mutex> caseLock(data->mu);
        if (c.isSend) {
          for (auto it = data->sendWaiters.begin(); it != data->sendWaiters.end(); ++it) {
            if (it->hf != self) {
              continue;
            }
            const bool closedByClose = it->closedWake;
            const bool wasConsumed = it->consumed;
            // A close wake still owns the value's pin; a receiver handoff
            // moved it with the value (Void here). Both entry fields are
            // read before the erase: the erase invalidates the iterator,
            // and a post-erase dereference lands in the deque's
            // annotated tail (container-overflow under ASan).
            ChannelUnpin(it->value);
            data->sendWaiters.erase(it);
            if (closedByClose) {
              verdict = 2;
            } else if (wasConsumed) {
              verdict = 1;
              commitIdx = static_cast<int64_t>(i);
              value = Slot::Void();
            }
            break;
          }
        } else {
          for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end(); ++it) {
            if (it->hf != self) {
              continue;
            }
            if (it->consumed && it->hasValue) {
              // Pin ownership moves with the copied value (erased
              // un-unpinned, unpinned here; returnPair's temp root covers
              // the pair construction).
              value = it->value;
              it->value = Slot::Void();
              ChannelUnpin(value);
              data->recvWaiters.erase(it);
              verdict = 1;
              commitIdx = static_cast<int64_t>(i);
            } else {
              data->recvWaiters.erase(it);
            }
            break;
          }
        }
      }
      if (verdict != 0) {
        teardownState();
        if (verdict == 1) {
          return returnPair(commitIdx, value);
        }
        throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                                 GetCurrentColLen());
      }
    }
    teardownState();
    return returnPair(-1, Slot::Void());
  };
  if (hasDeadline && TimeoutNow() >= deadline) {
    // Terminal timeout return: clear the parked select state. A stale state
    // makes the next call take the resume path, reuse the expired deadline,
    // and return instantly - a busy spin that never parks and starves the
    // event-loop pump (and every timer armed on it).
    return resolveDeadlineCases();
  }
  // Nothing ready and no consumed entry: register a waiter entry per case
  // channel and park. A deadline-less select parks with NO timer - its
  // wake sources are the registered peers (send/recv handoff, close) and
  // cancellation; an all-asleep timer-less park is the all-asleep
  // deadlock, reported by the quiescent-pump watchdog. A deadline parks
  // one timer at the true remaining time (no poll cap): its wake
  // re-dispatches into the expiry return below.
  if (self == nullptr) {
    throw RuntimeError("channelSelect would block the main coroutine", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  // (Re)build the park state. A resumed dispatch moves the previous state's
  // registrations (their channel pins transfer with the vector) so the
  // entries registered by the earlier park stay accounted for, then fills
  // in any missing case entry - an entry of ours that already sits in a
  // channel queue is reused as-is (it is still the rendezvous point, and
  // its pinned send value predates the re-parse).
  // Old-state deletion uses the same handshake as teardownState, with the
  // claim decided INSIDE the mutex: the registrations move out only when
  // this path wins the claim, so a concurrently firing teardown (kill/
  // abandonment) that marked dead first keeps the vector and runs the
  // deregistration, the timer cancel and the delete itself.
  std::vector<ChannelSelectState::Registration> oldRegs;
  bool oldClaimed = false;
  if (self->selectState != nullptr) {
    auto *old = static_cast<ChannelSelectState *>(self->selectState);
    {
      std::lock_guard<std::mutex> lock(old->mu);
      oldClaimed = !old->dead;
      if (oldClaimed) {
        oldRegs = std::move(old->registrations);
        old->dead = true;
      }
    }
    self->selectState = nullptr;
    if (oldClaimed) {
      if (old->timer != nullptr && eventLoop_ != nullptr) {
        LangEventLoopDelTimer(eventLoop_, old->timer);
      }
      delete old;
    }
  }
  auto *st = new ChannelSelectState();
  st->vm = this;
  st->hf = self;
  st->loop = eventLoop_;
  st->hasDeadline = hasDeadline;
  st->deadline = deadline;
  st->timer = nullptr;
  st->registrations = std::move(oldRegs);
  self->selectState = st;
  for (size_t i = 0; i < parsed.size(); ++i) {
    ChannelSelectCase &c = parsed[i];
    ChannelData *data = c.chan->chanData;
    bool known = false;
    for (auto &r : st->registrations) {
      if (r.chanObj == c.chan && r.isSend == c.isSend) {
        known = true;
        break;
      }
    }
    {
      std::lock_guard<std::mutex> caseLock(data->mu);
      bool haveEntry = false;
      if (c.isSend) {
        for (auto &w : data->sendWaiters) {
          if (w.hf == self) {
            haveEntry = true;
            break;
          }
        }
        if (!haveEntry) {
          ChannelSendWaiter w{self, c.sendValue, false, false};
          ChannelPin(w.value);
          data->sendWaiters.push_back(w);
        }
      } else {
        for (auto &w : data->recvWaiters) {
          if (w.hf == self) {
            haveEntry = true;
            break;
          }
        }
        if (!haveEntry) {
          ChannelRecvWaiter w{self, false, Slot(), false};
          data->recvWaiters.push_back(w);
        }
      }
    }
    if (!known) {
      memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::ChannelOp);
      GcRef(reinterpret_cast<GcHeader *>(c.chan));
      st->registrations.push_back({c.chan, c.isSend});
    }
  }

  // Register-window recheck: a peer may have completed a handoff into a
  // freshly registered entry (or readied a case) between the scan and the
  // registration. Same precedence as the first round: a landed handoff is
  // irrevocable and wins, then the readiness scan.
  round = runRound();
  if (!round.IsVoid()) {
    return round;
  }
  if (eventLoop_ != nullptr && hasDeadline) {
    // Exact sub-millisecond expiry test: truncating the remainder to whole
    // milliseconds read a 999us remainder as "0ms remaining" and turned the
    // park into an instant timeout return - a 1ms-timeout select busy-spun
    // through its caller's whole iteration budget without ever arming a
    // timer or parking (the quiescent-pump wedge: the sender stayed parked
    // on a full channel after every consumer exited its loop).
    const auto remaining = deadline - TimeoutNow();
    if (remaining <= std::chrono::steady_clock::duration::zero()) {
      // The deadline expired between the expiry check and the park: same
      // commit-or-abandon resolution as the first terminal return.
      return resolveDeadlineCases();
    }
    // Round the timer delay UP to a whole millisecond (min 1): the timer
    // must never fire before the deadline, and a sub-millisecond remainder
    // still arms a real timer - the resume path re-checks the deadline
    // exactly, so an overshoot converges on the timeout return.
    const auto remainUs = std::chrono::duration_cast<std::chrono::microseconds>(remaining).count();
    uint64_t delayMs = static_cast<uint64_t>((remainUs + 999) / 1000);
    if (delayMs < 1) {
      delayMs = 1;
    }
    if (delayMs > 0x7FFFFFFF) {
      // ~24.8 days: any legitimate select deadline fits the event loop's
      // 32-bit millisecond timers.
      delayMs = 0x7FFFFFFF;
    }
    st->timer = LangEventLoopAddTimer(eventLoop_, static_cast<uint32_t>(delayMs), ChannelSelectTimerCb, st);
  }
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] sel-park hf=%p id=%llu st=%p timer=%d regs=%zu\n", (void *)self,
                 (unsigned long long)self->logCoroId, (void *)st, st->timer != nullptr ? 1 : 0,
                 st->registrations.size());
  }
  try {
    CoroBlock(self);
  } catch (...) {
    // CoroBlock refused (nested-native block): dispose the parked select
    // state and its registrations, or a registered peer handoff would
    // CoroUnblock a frame that never resumes the wait.
    ChannelSelectTeardown(self);
    throw;
  }
  return Slot::Void();
}

}  // namespace vm
}  // namespace lang
