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

// POSIX backend for the signal module: a self-pipe plus one detached daemon
// watcher thread. The per-signal handler is async-signal-safe (a single
// write of the signal number to a non-blocking pipe); the watcher thread
// drains the pipe and forwards events through OnSignalArrived, which does
// the cross-thread-safe work (atomic flags + event loop post). Signal masks
// are left untouched at backend start; enabling a signal unblocks exactly
// that signal on the calling thread so kernel delivery reaches a thread
// running the handler without overriding an embedding host's mask.

#ifndef _WIN32

#include "signal_registry.h"

#include <csignal>
#include <errno.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

namespace alsignal {

namespace {

int gPipeRead = -1;
int gPipeWrite = -1;

void SignalHandler(int signum) {
  // Async-signal-safe: one non-blocking write; a full pipe drops the event,
  // which coalescing semantics already tolerate.
  if (gPipeWrite >= 0) {
    unsigned char byte = static_cast<unsigned char>(signum);
    ssize_t written = write(gPipeWrite, &byte, 1);
    (void)written;
  }
}

void *WatcherThreadMain(void *) {
  for (;;) {
    unsigned char buf[256];
    ssize_t n = read(gPipeRead, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      // Unexpected read failure: back off briefly instead of spinning.
      sleep(1);
      continue;
    }
    for (ssize_t i = 0; i < n; ++i) {
      OnSignalArrived(static_cast<int>(buf[i]));
    }
  }
  return nullptr;
}

}  // namespace

bool StartBackend(LangModuleApi *api) {
  (void)api;  // POSIX delivers SIGWINCH through the kernel; no resize hook.
  static std::once_flag once;
  // File-scope so a retry after a failed first attempt returns the real
  // verdict: a call-scope default-true value made every later call report
  // success even when the pipe or the watcher thread never came up.
  static bool started = false;
  std::call_once(once, []() {
    int fds[2];
    if (pipe(fds) != 0) {
      return;
    }
    // Exec'd children must not inherit either end.
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    // A full pipe must never block a signal handler.
    int flags = fcntl(fds[1], F_GETFL, 0);
    fcntl(fds[1], F_SETFL, flags | O_NONBLOCK);
    gPipeRead = fds[0];
    gPipeWrite = fds[1];

    pthread_t thread;
    if (pthread_create(&thread, nullptr, WatcherThreadMain, nullptr) != 0) {
      return;
    }
    pthread_detach(thread);
    started = true;
  });
  return started;
}

bool InstallHandler(int signum) {
  struct sigaction sa;
  sa.sa_handler = SignalHandler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = SA_RESTART;
  return sigaction(signum, &sa, nullptr) == 0;
}

bool UnblockSignalForDelivery(int signum) {
  // Unblock exactly the enabled signal on this thread. Blanket-unblocking
  // every waitable signal at backend start would override the mask an
  // embedding host installed; threads created after this call inherit the
  // unblocked state, so delivery always reaches a thread running the
  // handler once the signal is enabled.
  sigset_t unblock;
  sigemptyset(&unblock);
  sigaddset(&unblock, signum);
  return pthread_sigmask(SIG_UNBLOCK, &unblock, nullptr) == 0;
}

}  // namespace alsignal

#endif  // !_WIN32
