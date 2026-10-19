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

// Channel synchronization primitive (SPEC 13.12): VM::HandleChannelMethod
// and the channelSelect machinery, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"

#include <chrono>
#include <mutex>
#include <vector>

namespace lang {
namespace vm {

// ============================ Channel (SPEC 13.12) ============================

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

// channelSelect parked state: registrations + timer + completion markers.
// mu guards the delete handshake between the poll timer's callback (event
// loop thread) and the selecting coroutine's runner (a worker thread): the
// event loop runs timer callbacks OUTSIDE timersMutex (they may re-enter
// timer APIs), so LangEventLoopDelTimer cannot tell "already fired and
// done" from "callback in flight right now" - without the handshake the
// worker's resume-path delete raced the in-flight callback (ASan:
// heap-use-after-free read of st->loop in ChannelSelectTimerCb).
struct ChannelSelectCase {
  Object *chan;
  bool isSend;
  bool consumed;
  Slot sendValue;
};
struct ChannelSelectState {
  VM *vm;
  HeapFrame *hf;
  void *loop;
  bool hasDeadline{false};
  std::chrono::steady_clock::time_point deadline{};
  void *timer;
  std::mutex mu;
  bool dead{false};  // set under mu right before delete; a callback seeing it no-ops
};

static void ChannelSelectTimerCb(void *ctx, int, uint32_t) {
  auto *st = static_cast<ChannelSelectState *>(ctx);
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

// Remove every waiter entry this select registered, unpinning values.

void VM::ChannelSelectTeardown(HeapFrame *hf) {
  if (hf == nullptr || hf->selectState == nullptr) {
    return;
  }
  auto *st = static_cast<ChannelSelectState *>(hf->selectState);
  // Clear the frame field first so no fresh resume interpretation can pick
  // the state up, then run the delete handshake (a poll timer may be firing
  // on the event loop thread right now - same protocol as the in-intrinsic
  // delete paths).
  hf->selectState = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    st->dead = true;
  }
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
  for (auto it = data->recvWaiters.begin(); it != data->recvWaiters.end();) {
    if (it->hf == hf) {
      if (it->hasValue) {
        ChannelUnpin(it->value);
      }
      it = data->recvWaiters.erase(it);
    } else {
      ++it;
    }
  }
}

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
    // ChannelClosedError (SPEC 13.12: the value was dropped, not delivered).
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
    if (target != nullptr) {
      // Rendezvous handoff: complete the parked receiver directly. The entry
      // stays queued (consumed) so the receiver's re-dispatch recognizes it;
      // later senders skip it.
      target->value = args[0];
      ChannelPin(target->value);
      target->hasValue = true;
      target->consumed = true;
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
              pairObj->listData = pair;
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
          try {
            CoroBlock(self);
          } catch (...) {
            // CoroBlock refused (nested-native block): unwind the stale
            // registration inline (data->mu held) - see the send park.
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
      }
    }
    if (!data->buffer.empty()) {
      Slot value = data->buffer.front();
      data->buffer.pop_front();
      ChannelUnpin(value);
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
        pairObj->listData = pair;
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
        pairObj->listData = pair;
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
      pairObj->listData = pair;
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
      // already consumed by a receiver keep their handoff state.
      for (auto &w : data->sendWaiters) {
        if (w.consumed) {
          continue;
        }
        w.consumed = true;
        w.closedWake = true;
        if (w.hf != nullptr) {
          CoroUnblock(w.hf, nullptr);
        }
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
    return Slot::Int(static_cast<int64_t>(data->buffer.size()));
  }

  if (method == "closed") {
    return Slot::Bool(data->closed);
  }

  throw AttributeError("channel has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

Slot VM::IntrinsicChannelSelect(const SlotArgsView &args) {
  // Polling select: scan the cases in order; if none is ready, park with a
  // short poll timer and rescan on wake. Direct rendezvous participation
  // (a parked select completing a parked sender directly) is not implemented
  // yet - the scan consumes buffered values and parked senders, which covers
  // producer/consumer flows.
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
  // SPEC 13.12: an empty cases list is a TypeError, and a pure-int list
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
    // The wake may have come from a channel-side completion while the poll
    // timer is firing on the event loop thread RIGHT NOW: read the resume
    // parameters under the same handshake mutex the callback takes.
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
    deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    hasDeadline = true;
  }
  constexpr uint32_t kSelectPollMs = 5;

  // RAII temporary root for a Slot's heap payload (same contract as
  // GcCollector::TempRootGuard): roots the GcHeader behind pointer-typed
  // slots for the guarded scope; raw pointer/tensor/misc slots root nothing.
  // Needed wherever a popped or handed-off slot is held in C++ locals across
  // an allocation window - SweepPhase frees unmarked non-string objects
  // regardless of refcount, so refcount protection alone does not keep an
  // object alive across a barrier collect.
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
    pairObj->listData = pair;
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
    if (!data->buffer.empty()) {
      Slot value = data->buffer.front();
      data->buffer.pop_front();
      ChannelUnpin(value);
      return value;
    }
    for (auto &w : data->sendWaiters) {
      if (!w.consumed) {
        Slot value = w.value;
        // Same neutralization as the recv rendezvous: the pin moves with
        // the copied slot and the sender's resume must not Unpin twice.
        w.value = Slot::Void();
        w.consumed = true;
        ChannelUnpin(value);
        if (w.hf != nullptr) {
          CoroUnblock(w.hf, nullptr);
        }
        return value;
      }
    }
    return Slot();
  };

  // Level-triggered readiness scan (case order decides ties). Every
  // completion return below must delete a still-pending poll timer: the
  // timer callback dereferences the state, which is deleted here.
  self = E().currentCoro_;
  // Delete handshake (see ChannelSelectState::mu): mark dead under the lock
  // so a concurrently firing callback stops touching the state, THEN cancel
  // the pending timer (a no-op if it is already in flight - the callback
  // saw `dead` and will no-op too), then free. Called with channel case
  // locks held: the mutex is leaf-level (nothing below it is ever taken
  // while holding st->mu), so the nesting is safe.
  auto deletePollTimer = [&]() {
    if (self == nullptr || self->selectState == nullptr) {
      // Non-coroutine context (embedder RunFunction): no park state exists.
      return;
    }
    auto *oldState = static_cast<ChannelSelectState *>(self->selectState);
    {
      std::lock_guard<std::mutex> lock(oldState->mu);
      oldState->dead = true;
    }
    if (oldState->timer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, oldState->timer);
    }
    delete oldState;
    self->selectState = nullptr;
  };
  for (size_t i = 0; i < parsed.size(); ++i) {
    ChannelSelectCase &c = parsed[i];
    ChannelData *data = c.chan->chanData;
    // Parallel-safe: check + consume one channel at a time (no nesting
    // across channels, so no lock-order cycle between two selects).
    std::lock_guard<std::mutex> caseLock(data->mu);
    bool closedNow = data->closed;
    bool ready = false;
    if (!c.isSend) {
      ready = closedNow || !data->buffer.empty();
      if (!ready) {
        for (auto &w : data->sendWaiters) {
          if (!w.consumed) {
            ready = true;
            break;
          }
        }
      }
    } else {
      // A send case on a CLOSED channel is always "ready" - it must throw
      // ChannelClosedError at the scan instead of parking until the
      // deadline (readiness used to depend on buffer space, so an
      // unbuffered closed channel silently timed out instead).
      if (closedNow) {
        ready = true;
      } else {
        bool hasReceiver = false;
        for (auto &w : data->recvWaiters) {
          if (!w.consumed) {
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
      if (!data->buffer.empty() || [&] {
            for (auto &w : data->sendWaiters) {
              if (!w.consumed) {
                return true;
              }
            }
            return false;
          }()) {
        Slot value = performRecv(data);
        deletePollTimer();
        return returnPair(static_cast<int64_t>(i), value);
      }
      // Closed and drained.
      deletePollTimer();
      throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
    }
    if (closedNow) {
      deletePollTimer();
      throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
    }
    for (auto &w : data->recvWaiters) {
      if (!w.consumed) {
        w.value = c.sendValue;
        // The pin stays with the entry so the receiver's consumed-cleanup
        // drops it (same contract as the direct send handoff); unpinning
        // here would leave the receiver's resume one unref short.
        ChannelPin(w.value);
        w.hasValue = true;
        w.consumed = true;
        if (w.hf != nullptr) {
          CoroUnblock(w.hf, nullptr);
        }
        deletePollTimer();
        return returnPair(static_cast<int64_t>(i), Slot::Void());
      }
    }
    if (data->closed) {
      // The channel closed while this send case was being executed (or the
      // ready flag above routed a closed send case here): the value is not
      // delivered and the sender must observe the close.
      deletePollTimer();
      throw ChannelClosedError(kChannelClosedMsg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                               GetCurrentColLen());
    }
    ChannelPin(c.sendValue);
    data->buffer.push_back(c.sendValue);
    deletePollTimer();
    return returnPair(static_cast<int64_t>(i), Slot::Void());
  }

  // Nothing ready: park with a poll timer; on wake the instruction
  // re-dispatches and the scan runs again.
  if (self == nullptr) {
    throw RuntimeError("channelSelect would block the main coroutine", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  // Deadline-less select parks have no armed timer of their own: without a
  // possible waker this is the all-asleep deadlock (SPEC 13.3). A deadline
  // parks with a timer, which the check's event-loop scan would veto anyway
  // - but the timer is armed after the check, so veto by hasDeadline here.
  if (hasDeadline && std::chrono::steady_clock::now() >= deadline) {
    // Terminal timeout return: clear the parked select state. A stale state
    // makes the next call take the resume path, reuse the expired deadline,
    // and return instantly - a busy spin that never parks and starves the
    // event-loop pump (and every timer armed on it).
    deletePollTimer();
    return returnPair(-1, Slot::Void());
  }
  if (self->selectState != nullptr) {
    // Previous poll cycle's state: replace the timer (delete handshake as
    // in deletePollTimer - the old timer's callback may be firing on the
    // event loop thread right now).
    auto *old = static_cast<ChannelSelectState *>(self->selectState);
    {
      std::lock_guard<std::mutex> lock(old->mu);
      old->dead = true;
    }
    if (old->timer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, old->timer);
    }
    delete old;
    self->selectState = nullptr;
  }
  auto *st = new ChannelSelectState();
  st->vm = this;
  st->hf = self;
  st->loop = eventLoop_;
  st->hasDeadline = hasDeadline;
  st->deadline = deadline;
  st->timer = nullptr;
  self->selectState = st;
  if (eventLoop_ != nullptr) {
    uint32_t delay = kSelectPollMs;
    if (hasDeadline) {
      const auto remainingMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
      if (remainingMs <= 0) {
        delete st;
        self->selectState = nullptr;
        return returnPair(-1, Slot::Void());
      }
      delay = static_cast<uint32_t>(remainingMs < 5 ? remainingMs : 5);
    }
    st->timer = LangEventLoopAddTimer(eventLoop_, delay, ChannelSelectTimerCb, st);
  }
  try {
    CoroBlock(self);
  } catch (...) {
    // CoroBlock refused (nested-native block): dispose the parked select
    // state and its poll timer, or the timer keeps firing at a frame that
    // never resumes the wait.
    ChannelSelectTeardown(self);
    throw;
  }
  return Slot::Void();
}

}  // namespace vm
}  // namespace lang
