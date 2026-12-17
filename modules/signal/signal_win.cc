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

// Windows backend for the signal module. Console control events are the only
// asynchronously waitable signals on this platform: CTRL_C_EVENT maps to
// SIGINT and CTRL_BREAK_EVENT maps to SIGBREAK. The handler runs on a thread
// the OS spawns for console events, so it may freely flip the atomic pending
// flags and post onto the VM event loop via OnSignalArrived. Returning TRUE
// suppresses the default process termination, so it is reserved for events
// the signal module actually consumed (the signal is enabled); a dropped
// event returns FALSE so Ctrl+C keeps terminating an unconfigured run.
// close / logoff / shutdown events keep their default disposition (this
// module does not cover them).

#ifdef _WIN32

#include "signal_registry.h"

#include <csignal>
#include <mutex>
#include <windows.h>

namespace alsignal {

namespace {

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
  int signum = 0;
  switch (ctrlType) {
    case CTRL_C_EVENT:
      signum = SIGINT;
      break;
    case CTRL_BREAK_EVENT:
      signum = SIGBREAK;
      break;
    default:
      return FALSE;  // close/logoff/shutdown: default termination
  }
  // An enabled signal is recorded for delivery and the default termination
  // stays suppressed; a disabled one is dropped here and FALSE hands the
  // event to the next handler (the default terminate), so the behavior is
  // tied to enableSignals instead of the module being imported.
  if (!OnSignalArrived(signum)) {
    return FALSE;
  }
  return TRUE;
}

// VM-thread callback for console WINDOW_BUFFER_SIZE_EVENT records drained by
// the VM stdin paths (registered through LangModuleApi::SetWindowResizeHook).
// Runs in the same registry/broadcast machinery as the console ctrl events:
// a disabled SIGWINCH is dropped inside OnSignalArrived, and pending-flag
// coalescing collapses a resize storm into one wake.
void OnWindowResizeEvent(void *) { OnSignalArrived(kSigwinchNumber); }

}  // namespace

bool StartBackend(LangModuleApi *api) {
  static std::once_flag once;
  std::call_once(once, [api]() {
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    // The resize hook is best-effort registration: an older VM without the
    // API entry simply never forwards resize records (the signal stays
    // enable-able but unreachable, same as an unknown name).
    if (api != nullptr && api->Vm(api)->SetWindowResizeHook != nullptr) {
      api->Vm(api)->SetWindowResizeHook(api, OnWindowResizeEvent, nullptr);
    }
  });
  return true;
}

bool InstallHandler(int) {
  // A single console ctrl handler covers every waitable signal on Windows;
  // per-signal installation is a no-op here.
  return true;
}

bool UnblockSignalForDelivery(int) {
  // Console ctrl events are posted by the OS, not delivered through the
  // signal mask; there is nothing to unblock on Windows.
  return true;
}

}  // namespace alsignal

#endif  // _WIN32
