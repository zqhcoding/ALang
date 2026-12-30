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

// signal module -- coroutine-friendly async signal waits.
//
// Public API (module functions use camelCase):
//   signal.enableSignals(names)                  union-enable a list of signal names
//   signal.disableSignals(names)                 disable + clear pending + fail parked waits
//   signal.waitSignal(name[, timeoutMs]) -> bool (>0 wait; 0 non-blocking probe; <0 infinite)
//   signal.number(name) -> int                   platform signal number
//   signal.names() -> list                       waitable signal names on this platform
//
// Cross-thread model: the platform backend (POSIX self-pipe watcher thread /
// Windows console ctrl handler thread) only flips atomic flags and posts a
// completion onto the VM thread via the event loop. All waiter-list mutation,
// wake calls and timer management run on the VM thread, the same
// no-race invariant the pty module relies on. Typed errors are recorded while
// iterating VM containers and thrown only after the iteration returns, so C++
// exceptions never unwind through VM frames.

#include "signal_registry.h"
#include "coro_completion.h"
#include "lang_module.h"

#include <chrono>
#include <csignal>
#include <mutex>
#include <string>
#include <vector>

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

namespace alsignal {

namespace {

struct SignalNameEntry {
  const char *name;
  int num;
  bool waitable;
};

// Full standard-signal name table with real platform numbers taken from the
// <csignal> macros. Non-waitable entries: SIGKILL/SIGSTOP (the kernel cannot
// catch or block them) and the synchronous crash class (SIGILL/SIGTRAP/
// SIGABRT/SIGBUS/SIGFPE/SIGSEGV/SIGSYS) whose default process-termination
// semantics must stay intact.
#if defined(_WIN32)
const SignalNameEntry kSignalTable[] = {
  {"SIGINT", SIGINT, true},      // CTRL_C_EVENT
  {"SIGBREAK", SIGBREAK, true},  // CTRL_BREAK_EVENT
  // Synthetic entry: no kernel signal exists on Windows. Events are
  // console WINDOW_BUFFER_SIZE_EVENT records forwarded by the VM drain
  // path through the SetWindowResizeHook registration; the number
  // matches Linux so signal.number stays portable.
  {"SIGWINCH", kSigwinchNumber, true},
  {"SIGABRT", SIGABRT, false},
  {"SIGFPE", SIGFPE, false},
  {"SIGILL", SIGILL, false},
  {"SIGSEGV", SIGSEGV, false},
  {"SIGTERM", SIGTERM, false},
};
#else
const SignalNameEntry kSignalTable[] = {
  {"SIGHUP", SIGHUP, true},
  {"SIGINT", SIGINT, true},
  {"SIGQUIT", SIGQUIT, true},
  {"SIGILL", SIGILL, false},
  {"SIGTRAP", SIGTRAP, false},
  {"SIGABRT", SIGABRT, false},
#ifdef SIGIOT
  {"SIGIOT", SIGIOT, false},  // SIGABRT alias
#endif
#ifdef SIGEMT
  {"SIGEMT", SIGEMT, false},
#endif
  {"SIGBUS", SIGBUS, false},
  {"SIGFPE", SIGFPE, false},
  {"SIGKILL", SIGKILL, false},
  // Runtime-reserved: SIGUSR1 drives the VM's per-thread native stack
  // capture and SIGUSR2 is the external dump request signal (installed for
  // every VM - the SIGUSR2 default action is process termination, so the
  // handler must always be in place). Enabling either one would replace the
  // VM's own handlers and silently break the watchdog dump machinery, so
  // both are refused for enable and wait. number() still resolves them.
  {"SIGUSR1", SIGUSR1, false},
  {"SIGSEGV", SIGSEGV, false},
  {"SIGUSR2", SIGUSR2, false},
  {"SIGPIPE", SIGPIPE, true},
  {"SIGALRM", SIGALRM, true},
  {"SIGTERM", SIGTERM, true},
#ifdef SIGSTKFLT
  {"SIGSTKFLT", SIGSTKFLT, true},
#endif
  {"SIGCHLD", SIGCHLD, true},
#ifdef SIGCLD
  {"SIGCLD", SIGCLD, true},  // SIGCHLD alias
#endif
  {"SIGCONT", SIGCONT, true},
  {"SIGSTOP", SIGSTOP, false},
  {"SIGTSTP", SIGTSTP, true},
  {"SIGTTIN", SIGTTIN, true},
  {"SIGTTOU", SIGTTOU, true},
  // Runtime-reserved: the VM sends SIGURG to its own threads
  // for async slice preemption and GC safepoint suspension, so it is
  // permanently pending in user space and enabling it would also replace
  // the VM's installed handler. number() resolves it; enable/wait refuse.
  {"SIGURG", SIGURG, false},
  {"SIGXCPU", SIGXCPU, true},
  {"SIGXFSZ", SIGXFSZ, true},
  {"SIGVTALRM", SIGVTALRM, true},
  {"SIGPROF", SIGPROF, true},
  {"SIGWINCH", SIGWINCH, true},
  {"SIGIO", SIGIO, true},
#ifdef SIGPOLL
  {"SIGPOLL", SIGPOLL, true},  // SIGIO alias
#endif
#ifdef SIGLOST
  {"SIGLOST", SIGLOST, true},
#endif
#ifdef SIGPWR
  {"SIGPWR", SIGPWR, true},
#endif
#ifdef SIGINFO
  {"SIGINFO", SIGINFO, true},
#endif
  {"SIGSYS", SIGSYS, false},
#ifdef SIGUNUSED
  {"SIGUNUSED", SIGUNUSED, false},  // SIGSYS alias
#endif
};
#endif

constexpr int kSignalTableLen = static_cast<int>(sizeof(kSignalTable) / sizeof(kSignalTable[0]));

SignalRegistry &Registry() { return SignalRegistry::Instance(); }

CoroCompletionHub &Hub() { return CoroCompletionHub::Instance(); }

// Normalize "WINCH" to "SIGWINCH"; returns the canonical name.
std::string CanonicalName(const std::string &raw) {
  if (raw.compare(0, 3, "SIG") == 0) {
    return raw;
  }
  return "SIG" + raw;
}

enum NameError {
  kNameOk = 0,
  kNameUnknown,
  kNameNotWaitable,
  kNameGated,
};

// Capability-gate signal governance: while the gate is on, the host's
// termination/forensics signals can never be re-armed or waited on by
// script code (they are the kill switch); every other signal needs the
// 'signal' capability (--allow-signal). Audit mode downgrades every would-be
// denial to the structured stderr event line and proceeds. Returns a denial
// reason or nullptr when the operation may proceed (contract via
// CheckCapability: 0 allow, 1 gated, 2 protected).
static const char *SignalGateDenial(LangModuleApi *api, const std::string &canonicalName) {
  if (api->policy->CheckCapability == nullptr) {
    return nullptr;
  }
  int verdict = api->policy->CheckCapability(api, "signal", canonicalName.c_str());
  if (verdict == 2) {
    return "protected";
  }
  if (verdict == 1) {
    return "gated";
  }
  return nullptr;
}

// Resolve a name without throwing. numOut/waitableOut valid only when ok.
NameError ResolveName(const std::string &raw, int *numOut, std::string *canonicalOut) {
  std::string name = CanonicalName(raw);
  bool waitable = false;
  int num = LookupSignalName(name, &waitable);
  if (num < 0) {
    return kNameUnknown;
  }
  if (!waitable) {
    return kNameNotWaitable;
  }
  if (numOut != nullptr) {
    *numOut = num;
  }
  if (canonicalOut != nullptr) {
    *canonicalOut = name;
  }
  return kNameOk;
}

// Wake a completed waiter. On a rejected wakeup (the coroutine is
// temporarily parked elsewhere, e.g. on the cooperative stdout lock) the
// waiter stays registered and the pump is re-posted until delivered, the
// waiter dies (resume/abandon consumed it), or removal at VM shutdown.
// Every invocation consumes exactly one caller-held reference; each hub
// hop carries its own, so a waiter freed by the resume/abandon path is
// never pumped on freed memory.
void PumpWaiter(SignalWaiter *w) {
  if (w->dead.load(std::memory_order_acquire)) {
    SignalWaiterRelease(w);
    return;
  }
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = w->heapFrame;
  wakeOpts.ioContext = w;
  int delivered = LANG_WAKE_REJECTED;
  w->api->coro->Wake(w->api, &wakeOpts, &delivered);
  if (delivered == LANG_WAKE_DELIVERED) {
    {
      SignalRegistry &r = Registry();
      std::lock_guard<std::mutex> lk(r.mu);
      auto &waiters = r.waiters;
      for (auto it = waiters.begin(); it != waiters.end(); ++it) {
        if (*it == w) {
          waiters.erase(it);
          break;
        }
      }
    }
    SignalWaiterRelease(w);
    return;
  }
  if (w->dead.load(std::memory_order_acquire)) {
    // The parked call resumed or was abandoned while this pump was in
    // flight: the waiter's ownership already transferred - stop re-posting.
    SignalWaiterRelease(w);
    return;
  }
  SignalWaiterRetain(w);
  Hub().PostCompletion(
    [](void *ctx) {
      SignalWaiter *pw = static_cast<SignalWaiter *>(ctx);
      PumpWaiter(pw);
    },
    w);
  SignalWaiterRelease(w);
}

// Cancel the timeout timer of a completed waiter (VM thread only).
void CancelWaiterTimer(SignalWaiter *w) {
  if (w->timerHandle != nullptr) {
    Hub().DelTimer(w->timerHandle.exchange(nullptr));
  }
}

// Event loop timer callback: WaitSignal timeout elapsed. Runs on VM thread.
void OnWaitTimer(void *ctxVoid) {
  auto *w = static_cast<SignalWaiter *>(ctxVoid);
  {
    std::lock_guard<std::mutex> lk(Registry().mu);
    if (w->completed) {
      return;  // signal delivery won the race
    }
    w->completed = true;
    w->timedOut = true;
  }
  SignalWaiterRetain(w);
  PumpWaiter(w);
}

// Event loop callback: drain pending flags into parked waiters. Runs on VM
// thread. A pending flag with no waiter is intentionally KEPT so the signal
// that arrived between waits stays observable to the next WaitSignal.
void OnSignalDelivery(void *) {
  std::vector<SignalWaiter *> wakeList;
  {
    SignalRegistry &r = Registry();
    std::lock_guard<std::mutex> lk(r.mu);
    for (int sig = 1; sig <= SIGNAL_MAX_NUM; ++sig) {
      if (!r.pending[sig].load()) {
        continue;
      }
      bool any = false;
      for (SignalWaiter *w : r.waiters) {
        if (w->signum == sig && !w->completed) {
          w->completed = true;
          wakeList.push_back(w);
          any = true;
        }
      }
      if (any) {
        r.pending[sig].store(false);
      }
    }
  }
  for (SignalWaiter *w : wakeList) {
    CancelWaiterTimer(w);
    SignalWaiterRetain(w);
    PumpWaiter(w);
  }
}

bool IsListArg(LangModuleApi *api, const LangSlot *slot) {
  return slot->type == LANG_SLOT_OBJECT && api->ContainerKind(api, *slot) == LANG_CONTAINER_LIST;
}

// Per-element error slot for Iter/Next passes; errors are thrown by the
// caller after the iteration completes (never inside the VM callback).
struct NameIterState {
  NameError err;
  std::string rawName;
  bool failed;
  bool installFailed;            // OS handler installation failed (OSError, not ValueError)
  const char *gateDenial;        // capability-gate denial reason (kNameGated)
  std::vector<int> appliedNums;  // enable path: signals enabled by this call (rollback on install failure)
};

// Pass 1 of enableSignals: resolve every name and check the capability gate
// WITHOUT touching any registry state. A bad name in the middle of the list
// must fail the whole call before any signal has been enabled, otherwise the
// call half-applies (earlier entries armed, later ones rejected).
int ValidateEnableElementCb(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *st = static_cast<NameIterState *>(userCtx);
  if (st->failed) {
    return 1;
  }
  if (elem->type != LANG_SLOT_STRING || elem->value.strVal == nullptr) {
    st->failed = true;
    st->err = kNameUnknown;
    st->rawName = "<non-string>";
    return 1;
  }
  st->rawName = elem->value.strVal;
  int num = -1;
  std::string canonical;
  st->err = ResolveName(st->rawName, &num, &canonical);
  if (st->err != kNameOk) {
    st->failed = true;
    return 1;
  }
  const char *gateDenial = SignalGateDenial(api, canonical);
  if (gateDenial != nullptr) {
    st->failed = true;
    st->err = kNameGated;
    st->gateDenial = gateDenial;
    st->rawName = canonical;
    return 1;
  }
  return 0;
}

// Pass 2 of enableSignals: every name is already validated, so install and
// enable. An OS installation failure records installFailed; the caller rolls
// back the enables recorded in appliedNums so a failed call leaves nothing
// half-armed.
int ApplyEnableElementCb(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *st = static_cast<NameIterState *>(userCtx);
  if (st->failed) {
    return 1;
  }
  st->rawName = elem->value.strVal;
  int num = -1;
  std::string canonical;
  st->err = ResolveName(st->rawName, &num, &canonical);
  if (st->err != kNameOk) {
    st->failed = true;
    return 1;
  }
  SignalRegistry &r = Registry();
  if (!r.handlerInstalled[num].load()) {
    if (!InstallHandler(num)) {
      st->failed = true;
      st->installFailed = true;
      st->rawName = canonical;
      return 1;
    }
    if (!UnblockSignalForDelivery(num)) {
      // The handler is installed but this thread cannot receive the signal;
      // treat it like an installation failure so the caller rolls back.
      st->failed = true;
      st->installFailed = true;
      st->rawName = canonical;
      return 1;
    }
    r.handlerInstalled[num].store(true);
  }
  r.enabled[num].store(true);
  st->appliedNums.push_back(num);
  return 0;
}

int DisableElementCb(LangModuleApi *api, LangSlot *elem, void *userCtx) {
  auto *st = static_cast<NameIterState *>(userCtx);
  if (st->failed) {
    return 1;
  }
  if (elem->type != LANG_SLOT_STRING || elem->value.strVal == nullptr) {
    st->failed = true;
    st->err = kNameUnknown;
    st->rawName = "<non-string>";
    return 1;
  }
  st->rawName = elem->value.strVal;
  int num = -1;
  std::string canonical;
  st->err = ResolveName(st->rawName, &num, &canonical);
  if (st->err != kNameOk) {
    st->failed = true;
    return 1;
  }
  SignalRegistry &r = Registry();
  r.enabled[num].store(false);
  r.pending[num].store(false);
  // Fail any parked WaitSignal on this signal: it can no longer be woken.
  std::vector<SignalWaiter *> wakeList;
  {
    std::lock_guard<std::mutex> lk(r.mu);
    for (SignalWaiter *w : r.waiters) {
      if (w->signum == num && !w->completed) {
        w->completed = true;
        w->timedOut = true;
        wakeList.push_back(w);
      }
    }
  }
  for (SignalWaiter *w : wakeList) {
    CancelWaiterTimer(w);
    // Same ownership shape as the delivery and timeout wake paths: PumpWaiter
    // consumes one reference on the successful resume, so the failing-disable
    // path must supply one or the waiter is freed under the parked coroutine
    // (the resume then dereferences freed memory).
    SignalWaiterRetain(w);
    PumpWaiter(w);
  }
  return 0;
}

// Throw for a recorded iteration error. installFailed marks the
// handler-installation failure case (OSError instead of ValueError).
void RaiseNameIterError(LangModuleApi *api, const NameIterState &st) {
  if (st.err == kNameGated) {
    if (st.gateDenial != nullptr && strcmp(st.gateDenial, "protected") == 0) {
      RaiseErr(api, "CapabilityError",
               ("signal: '" + st.rawName +
                "' is a protected termination/forensics signal -- it cannot be re-armed or waited on in "
                "gated mode")
                 .c_str());
    } else {
      RaiseErr(api, "CapabilityError",
               ("signal: '" + st.rawName + "' requires the 'signal' capability (--allow-signal)").c_str());
    }
    return;
  }
  if (st.installFailed) {
    RaiseErr(api, "OSError", ("signal: failed to install handler for " + st.rawName).c_str());
    return;
  }
  if (st.err == kNameUnknown) {
    RaiseErr(api, "ValueError", ("signal: unknown signal name '" + st.rawName + "'").c_str());
    return;
  }
  RaiseErr(api, "ValueError", ("signal: '" + st.rawName + "' cannot be waited on this platform").c_str());
}

// VM shutdown with a coroutine abandoned in CORO_WAITING (also the
// cancel-time abandon hook): unregister the waiter, mark it dead so
// in-flight pumps stop re-posting, and drop the parked call's reference -
// a pump still in the hub keeps its own reference and drains cleanly.
void WaiterCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  auto *dead = static_cast<SignalWaiter *>(info->ctx);
  SignalRegistry &r = Registry();
  {
    std::lock_guard<std::mutex> lk(r.mu);
    for (auto it = r.waiters.begin(); it != r.waiters.end(); ++it) {
      if (*it == dead) {
        r.waiters.erase(it);
        break;
      }
    }
  }
  if (dead->timerHandle != nullptr) {
    Hub().DelTimer(dead->timerHandle.exchange(nullptr));
  }
  dead->dead.store(true, std::memory_order_release);
  SignalWaiterRelease(dead);
}

// Unregister and free a waiter whose parking never took effect (timer
// allocation failure or a park refusal).
void RemoveAndFreeWaiter(SignalWaiter *w) {
  SignalRegistry &r = Registry();
  {
    std::lock_guard<std::mutex> lk(r.mu);
    for (auto it = r.waiters.begin(); it != r.waiters.end(); ++it) {
      if (*it == w) {
        r.waiters.erase(it);
        break;
      }
    }
  }
  CancelWaiterTimer(w);
  w->dead.store(true, std::memory_order_release);
  SignalWaiterRelease(w);
}

}  // namespace

// ---------- registry / lookup (platform-independent) ----------

SignalRegistry &SignalRegistry::Instance() {
  static SignalRegistry instance;
  return instance;
}

int LookupSignalName(const std::string &name, bool *waitable) {
  for (int i = 0; i < kSignalTableLen; ++i) {
    if (name == kSignalTable[i].name) {
      if (waitable != nullptr) {
        *waitable = kSignalTable[i].waitable;
      }
      return kSignalTable[i].num;
    }
  }
  return -1;
}

std::vector<std::string> WaitableSignalNames() {
  std::vector<std::string> names;
  for (int i = 0; i < kSignalTableLen; ++i) {
    if (kSignalTable[i].waitable) {
      names.push_back(kSignalTable[i].name);
    }
  }
  return names;
}

// Entry point for backend threads when a raw signal event arrives. Returns
// true when the signal is enabled and the event was recorded for delivery;
// false when the signal is disabled and the event was dropped (the Windows
// console ctrl handler uses the result to keep the default termination
// disposition for events nothing is listening to). Drops keep pending clean.
bool OnSignalArrived(int signum) {
  if (signum < 1 || signum > SIGNAL_MAX_NUM) {
    return false;
  }
  SignalRegistry &r = Registry();
  if (!r.enabled[signum].load()) {
    return false;  // dropped while disabled; pending stays clean
  }
  r.pending[signum].store(true);
  // Non-coroutine (condvar) waiters recheck pending under mu; coroutine
  // waiters are woken by the delivery callback posted to the VM thread.
  r.nonCoroCv.notify_all();
  Hub().PostCompletion([](void *ctx) { OnSignalDelivery(ctx); }, nullptr);
  return true;
}

// ---------- module functions ----------

namespace {

LangSlot SigEnableSignals(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || !IsListArg(api, &args[0])) {
    RaiseErr(api, "TypeError", "signal.EnableSignals requires a list of signal names");
    return api->MakeVoid(api);
  }
  Hub().Initialize(api);
  if (!StartBackend(api)) {
    RaiseErr(api, "OSError", "signal.EnableSignals: failed to start the signal watcher");
    return api->MakeVoid(api);
  }

  // Pass 1: validate. Non-strings and unknown/gated names fail the whole
  // call here, before any registry state moved.
  NameIterState st{kNameOk, "", false, false, nullptr, {}};
  LangSlot iterSlot4 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey4{};
  iterKey4.type = LANG_SLOT_VOID;
  LangSlot iterVal4{};
  iterVal4.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot4, &iterKey4, &iterVal4)) {
    if (ValidateEnableElementCb(api, &iterVal4, &st) != 0) {
      break;
    }
  };
  if (st.failed && st.err == kNameUnknown && st.rawName == "<non-string>") {
    RaiseErr(api, "TypeError", "signal.EnableSignals: signal names must be strings");
    return api->MakeVoid(api);
  }
  if (st.failed) {
    RaiseNameIterError(api, st);
    return api->MakeVoid(api);
  }

  // Pass 2: apply. An OS install failure rolls back the enables this call
  // already made so nothing is left half-armed.
  st = NameIterState{kNameOk, "", false, false, nullptr, {}};
  LangSlot iterSlot5 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey5{};
  iterKey5.type = LANG_SLOT_VOID;
  LangSlot iterVal5{};
  iterVal5.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot5, &iterKey5, &iterVal5)) {
    if (ApplyEnableElementCb(api, &iterVal5, &st) != 0) {
      break;
    }
  };
  if (st.installFailed) {
    SignalRegistry &r = Registry();
    for (int num : st.appliedNums) {
      r.enabled[num].store(false);
    }
    RaiseNameIterError(api, st);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}

LangSlot SigDisableSignals(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || !IsListArg(api, &args[0])) {
    RaiseErr(api, "TypeError", "signal.DisableSignals requires a list of signal names");
    return api->MakeVoid(api);
  }

  NameIterState st{kNameOk, "", false, false, nullptr, {}};
  LangSlot iterSlot6 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey6{};
  iterKey6.type = LANG_SLOT_VOID;
  LangSlot iterVal6{};
  iterVal6.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot6, &iterKey6, &iterVal6)) {
    if (DisableElementCb(api, &iterVal6, &st) != 0) {
      break;
    }
  };
  if (st.failed && st.err == kNameUnknown && st.rawName == "<non-string>") {
    RaiseErr(api, "TypeError", "signal.DisableSignals: signal names must be strings");
    return api->MakeVoid(api);
  }
  if (st.failed) {
    RaiseNameIterError(api, st);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}

LangSlot SigWaitSignal(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume path: the VM re-entered this native function after the wake.
  if (api->coro->ResumeContext(api) != nullptr) {
    auto *w = static_cast<SignalWaiter *>(api->coro->ResumeContext(api));
    bool timedOut = w->timedOut;
    // Ownership transfers from the parked call: mark dead (an in-flight
    // pump stops re-posting) and drop its reference.
    w->dead.store(true, std::memory_order_release);
    SignalWaiterRelease(w);
    return api->MakeBool(api, timedOut ? 0 : 1);
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    RaiseErr(api, "TypeError", "signal.WaitSignal requires a signal name string");
    return api->MakeVoid(api);
  }
  int64_t timeoutMs = -1;
  if (argc >= 2) {
    if (args[1].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "signal.WaitSignal: timeoutMs must be an int");
      return api->MakeVoid(api);
    }
    timeoutMs = args[1].value.intVal;
    // The coroutine timer is a 32-bit millisecond countdown; a 64-bit
    // timeout spelling truncated through uint32_t wraps 2^32 into an
    // immediate timeout (and 2^32+N into N), so out-of-range values are
    // refused instead of silently waking early.
    if (timeoutMs > 4294967295LL) {
      RaiseErr(api, "ValueError",
               "signal.WaitSignal: timeoutMs out of range (the wait timer is a 32-bit millisecond countdown)");
      return api->MakeVoid(api);
    }
  }

  std::string raw = args[0].value.strVal;
  int signum = -1;
  std::string canonical;
  NameError err = ResolveName(raw, &signum, &canonical);
  if (err == kNameUnknown) {
    RaiseErr(api, "ValueError", ("signal: unknown signal name '" + raw + "'").c_str());
    return api->MakeVoid(api);
  }
  if (err == kNameNotWaitable) {
    RaiseErr(api, "ValueError", ("signal: '" + canonical + "' cannot be waited on this platform").c_str());
    return api->MakeVoid(api);
  }
  const char *gateDenial = SignalGateDenial(api, canonical);
  if (gateDenial != nullptr) {
    if (strcmp(gateDenial, "protected") == 0) {
      RaiseErr(api, "CapabilityError",
               ("signal: '" + canonical +
                "' is a protected termination/forensics signal -- it cannot be re-armed or waited on in "
                "gated mode")
                 .c_str());
    } else {
      RaiseErr(api, "CapabilityError",
               ("signal: '" + canonical + "' requires the 'signal' capability (--allow-signal)").c_str());
    }
    return api->MakeVoid(api);
  }

  SignalRegistry &r = Registry();
  if (!r.enabled[signum].load()) {
    RaiseErr(api, "ValueError",
             ("signal.WaitSignal: '" + canonical + "' is not enabled; call signal.enableSignals first").c_str());
    return api->MakeVoid(api);
  }

  // Fast path: the signal is already pending (arrived while nobody waited,
  // or coalesced earlier). Consumes the pending flag.
  if (r.pending[signum].exchange(false)) {
    return api->MakeBool(api, 1);
  }
  if (timeoutMs == 0) {
    return api->MakeBool(api, 0);  // non-blocking probe found nothing
  }

  Hub().Initialize(api);

  if (api->coro->Frame(api) == nullptr) {
    // Non-coroutine context (top-level script): block this thread on the
    // registry condvar. Nothing else on the VM can progress meanwhile, the
    // same semantics as a blocking time.sleep at top level.
    std::unique_lock<std::mutex> lk(r.mu);
    if (timeoutMs < 0) {
      for (;;) {
        if (r.pending[signum].exchange(false)) {
          return api->MakeBool(api, 1);
        }
        r.nonCoroCv.wait(lk);
      }
    }
    // Under a host-driven virtual clock the timeout passes on virtual time:
    // the wait polls in short slices and returns once the host has advanced
    // the clock to the deadline, never because real time elapsed.
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->IsVirtualClock != nullptr && vmApi->IsVirtualClock(api) != 0 &&
        vmApi->MonotonicNowNs != nullptr) {
      const int64_t deadlineNs = vmApi->MonotonicNowNs(api) + static_cast<int64_t>(timeoutMs) * 1000000LL;
      for (;;) {
        if (r.pending[signum].exchange(false)) {
          return api->MakeBool(api, 1);
        }
        if (vmApi->MonotonicNowNs(api) >= deadlineNs) {
          return api->MakeBool(api, r.pending[signum].exchange(false) ? 1 : 0);
        }
        r.nonCoroCv.wait_for(lk, std::chrono::milliseconds(1));
      }
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
      if (r.pending[signum].exchange(false)) {
        return api->MakeBool(api, 1);
      }
      if (r.nonCoroCv.wait_until(lk, deadline) == std::cv_status::timeout) {
        return api->MakeBool(api, r.pending[signum].exchange(false) ? 1 : 0);
      }
    }
  }

  // Coroutine context: park via the coroutine table's Park; woken by the delivery
  // callback (signal) or the event loop timer (timeout), both on VM thread.
  auto *w = new SignalWaiter();
  w->api = api;
  w->heapFrame = api->coro->Frame(api);
  w->signum = signum;
  w->timedOut = false;
  w->completed = false;
  w->timerHandle = nullptr;
  {
    std::lock_guard<std::mutex> lk(r.mu);
    r.waiters.push_back(w);
  }
  if (timeoutMs > 0) {
    w->timerHandle = Hub().AddTimer(static_cast<uint32_t>(timeoutMs), OnWaitTimer, w);
    if (w->timerHandle == nullptr) {
      RemoveAndFreeWaiter(w);
      RaiseErr(api, "OSError", "signal.WaitSignal: failed to add the timeout timer");
      return api->MakeVoid(api);
    }
  }

  // The park can refuse (nested native call): the waiter and its timer are
  // already registered at that point, and leaving them behind makes the
  // timer an orphan that pumps a coroutine already running (permanent
  // repost churn burning a core). Tear the registration down; the pending
  // RuntimeError is raised at the call boundary.
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = w;
    parkOpts.cleanup = WaiterCleanup;
    parkOpts.abandon = WaiterCleanup;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      RemoveAndFreeWaiter(w);
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}

LangSlot SigNumber(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    RaiseErr(api, "TypeError", "signal.Number requires a signal name string");
    return api->MakeInt(api, 0);
  }
  std::string raw = args[0].value.strVal;
  bool waitable = false;
  int num = LookupSignalName(CanonicalName(raw), &waitable);
  if (num < 0) {
    RaiseErr(api, "ValueError", ("signal: unknown signal name '" + raw + "'").c_str());
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, num);
}

LangSlot SigNames(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (const std::string &name : WaitableSignalNames()) {
    LangSlot elem = api->MakeString(api, name.data(), name.size());
    api->Set(api, list, api->MakeVoid(api), elem, LANG_SET_APPEND);
  }
  return list;
}

}  // namespace

}  // namespace alsignal

static const LangFunctionReg kSignalFunctions[] = {
  LANG_FUNC("enableSignals", alsignal::SigEnableSignals, nullptr, -1, nullptr),
  LANG_FUNC("disableSignals", alsignal::SigDisableSignals, nullptr, -1, nullptr),
  LANG_FUNC("waitSignal", alsignal::SigWaitSignal, nullptr, -1, nullptr),
  LANG_FUNC("number", alsignal::SigNumber, nullptr, -1, nullptr),
  LANG_FUNC("names", alsignal::SigNames, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kSignalFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
