#ifndef _WIN32

#include "pty_adapter.h"
#include "pty_context.h"
#include "pty_util.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/wait.h>
#include <cerrno>
#include <signal.h>
#include <unistd.h>
#include <ctime>
#include <cerrno>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static LangSlot PtyFinalize(LangModuleApi *api, LangSlot *args, int argc);

static const int kPtyBufSize = 65536;
static const int kDefaultRows = 24;
static const int kDefaultCols = 80;

// Monotonic clock in milliseconds for wait-window deadlines.
static double PtyNowMs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
}

// Sleep ~ms with EINTR safety: nanosleep retries with the remaining time
// the kernel fills in. poll() cannot pace these windows - it does not
// auto-restart on EINTR (SA_RESTART does not cover it) and the host VM's
// signal activity interrupts every call, which collapses naive timeout
// windows to ~0ms and turns bounded waits into instant timeouts.
static void PtyPacedSleepMs(long ms) {
  struct timespec req;
  req.tv_sec = ms / 1000;
  req.tv_nsec = (ms % 1000) * 1000000L;
  while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    // retry with the remaining time
  }
}

// poll() with EINTR-safe remaining-time pacing; timeoutMs < 0 waits
// indefinitely (retrying across interrupts). Returns poll's verdict.
static int PtyPollFd(struct pollfd *pfd, int timeoutMs) {
  if (timeoutMs == 0) {
    return poll(pfd, 1, 0);
  }
  double deadline = timeoutMs < 0 ? 0.0 : PtyNowMs() + timeoutMs;
  for (;;) {
    int slice = timeoutMs;
    if (timeoutMs >= 0) {
      double remaining = deadline - PtyNowMs();
      if (remaining <= 0) {
        return 0;
      }
      slice = remaining < timeoutMs ? static_cast<int>(remaining) : timeoutMs;
      if (slice < 0) {
        slice = 0;
      }
    }
    int ret = poll(pfd, 1, slice);
    if (ret >= 0 || errno != EINTR) {
      return ret;
    }
  }
}

// Free a PtyAsyncContext (resultStr + errorMsg + struct). Shared by the
// resume path and the per-call cleanup passed to CoroBlockWithCleanup so
// VM shutdown can free contexts from coroutines abandoned in CORO_WAITING.
static void PtyAsyncContextFree(PtyAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  free(ctx->resultStr);
  free(ctx->errorMsg);
  free(ctx);
}

// Per-call cleanup passed to CoroBlockWithCleanup. VM shutdown invokes this
// for HeapFrames abandoned in CORO_WAITING state, freeing the
// PtyAsyncContext that would otherwise leak at process exit.
static void PtyCoroContextCleanup(void *ctx) { PtyAsyncContextFree(static_cast<PtyAsyncContext *>(ctx)); }

static int GetMasterFd(LangModuleApi *api, void *obj) {
  LangSlot fdSlot = api->GetAttr(api, obj, "__masterFd");
  if (fdSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<int>(fdSlot.value.intVal);
}

static pid_t GetChildPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot = api->GetAttr(api, obj, "__childPid");
  if (pidSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<pid_t>(pidSlot.value.intVal);
}

// Terminate the child: SIGTERM, ~2s grace, then SIGKILL; reap the zombie.
// The wait sections run inside a native wait point: a child stuck exiting
// (its final pty write held by the kernel) makes the blocking waitpid below
// unbounded, and a finalizer-triggered terminate would otherwise stall the
// GC-sweeping executor outside any quorum accounting.
static void TerminateChild(LangModuleApi *api, void *obj) {
  pid_t childPid = GetChildPid(api, obj);
  if (childPid <= 0) {
    return;
  }

  kill(childPid, SIGTERM);
  // Fetch the attribute before entering the wait region: the wrapped span
  // must stay free of module-API calls (pure syscalls only).
  int masterFd = GetMasterFd(api, obj);
  int status = 0;
  bool reaped = false;
  bool closedMaster = false;
  api->BeginNativeWait(api);
  // EINTR-safe grace: poll()-paced loops collapse under the host VM's
  // signal activity (poll is not auto-restarted on EINTR), so the grace
  // deadline is monotonic-clock based and the pacing retries EINTR.
  double graceDeadline = PtyNowMs() + 2000.0;
  for (;;) {
    pid_t r = waitpid(childPid, &status, WNOHANG);
    if (r == childPid) {
      reaped = true;
      break;
    }
    if (r == -1) {
      break;
    }
    if (PtyNowMs() >= graceDeadline) {
      break;
    }
    PtyPacedSleepMs(50);
  }
  if (!reaped) {
    kill(childPid, SIGKILL);
    // A child stuck writing to a full pty slave cannot finish exiting (the
    // kernel holds it in the exit path until the write completes), so waitpid
    // below would block forever. Closing the master fd makes the slave see a
    // hangup, the stuck write fails with EIO, and the child can be reaped.
    if (masterFd >= 0) {
      close(masterFd);
      closedMaster = true;
    }
    // Blocking reap: retry EINTR (a handled signal interrupting the wait
    // must not lose the zombie).
    pid_t r = 0;
    do {
      r = waitpid(childPid, &status, 0);
    } while (r == -1 && errno == EINTR);
    if (r == childPid) {
      reaped = true;
    }
  }
  api->EndNativeWait(api);
  if (closedMaster) {
    api->SetAttr(api, obj, "__masterFd", api->MakeInt(-1));
  }
  api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
}

// ========== PtySpawn ==========

LangSlot PtySpawn(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    api->ThrowTypedError(api, "TypeError", "pty.spawn: first argument must be an array of strings");
    return api->MakeVoid();
  }

  int rows = kDefaultRows;
  int cols = kDefaultCols;
  int nextArg = 1;
  if (argc > nextArg && args[nextArg].type == LANG_SLOT_INT) {
    rows = static_cast<int>(args[nextArg].value.intVal);
    ++nextArg;
  }
  if (argc > nextArg && args[nextArg].type == LANG_SLOT_INT) {
    cols = static_cast<int>(args[nextArg].value.intVal);
    ++nextArg;
  }

  std::vector<std::string> argv;
  if (BuildArgvFromList(api, &args[0], argv) != 0) {
    api->ThrowTypedError(api, "TypeError", "pty.spawn: argv must be a non-empty array of strings");
    return api->MakeVoid();
  }

  struct winsize ws;
  ws.ws_row = static_cast<unsigned short>(rows);
  ws.ws_col = static_cast<unsigned short>(cols);
  ws.ws_xpixel = 0;
  ws.ws_ypixel = 0;

  int masterFd;
  pid_t childPid = forkpty(&masterFd, nullptr, nullptr, &ws);
  if (childPid == -1) {
    api->ThrowTypedError(api, "OSError", "pty.spawn: forkpty failed");
    return api->MakeVoid();
  }

  if (childPid == 0) {
    // Child process - argv holds std::string copies, so the c_str() pointers
    // remain valid in the forked child until execvp replaces the process image.
    std::vector<char *> childArgv;
    childArgv.reserve(argv.size() + 1);
    for (auto &s : argv) {
      childArgv.push_back(const_cast<char *>(s.c_str()));
    }
    childArgv.push_back(nullptr);

    execvp(childArgv[0], childArgv.data());
    _exit(127);
  }

  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    close(masterFd);
    kill(childPid, SIGTERM);
    return api->MakeVoid();
  }

  api->SetAttr(api, obj.value.objVal, "__masterFd", api->MakeInt(static_cast<long>(masterFd)));
  api->SetAttr(api, obj.value.objVal, "__childPid", api->MakeInt(static_cast<long>(childPid)));

  api->RegisterObjectMethod(api, obj.value.objVal, "write", PtyWrite, 1);
  api->RegisterObjectMethod(api, obj.value.objVal, "read", PtyRead, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "poll", PtyPoll, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "pid", PtyPid, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "wait", PtyWait, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "kill", PtyKill, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "close", PtyClose, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "setSize", PtySetSize, 2);
  api->RegisterObjectMethod(api, obj.value.objVal, "getSize", PtyGetSize, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "readBytes", PtyReadBytes, -1);
  api->RegisterObjectMethod(api, obj.value.objVal, "fileno", PtyFileno, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "__finalize", PtyFinalize, 0);

  return obj;
}

// ========== PtyWrite ==========

LangSlot PtyWrite(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowTypedError(api, "OSError", "pty: PTY is not open");
    return api->MakeVoid();
  }

  if (argc < 1 || (args[0].type != LANG_SLOT_STRING && args[0].type != LANG_SLOT_BYTES)) {
    api->ThrowTypedError(api, "TypeError", "pty.write: argument must be str or bytes");
    return api->MakeVoid();
  }

  const char *data = nullptr;
  size_t len = 0;
  if (args[0].type == LANG_SLOT_STRING) {
    data = args[0].value.strVal;
    len = strlen(data);
  } else {
    data = ((LangBytesBuffer *)args[0].value.ptrVal)->data;
    len = ((LangBytesBuffer *)args[0].value.ptrVal)->len;
  }
  if (len == 0) {
    return api->MakeInt(0);
  }

  size_t total = 0;
  // The write drain runs inside a native wait point: the master fd is
  // blocking, so a full pty input buffer with a child that never reads stalls
  // the executor for an unbounded time. Error classification happens after
  // EndNativeWait - the wrapped region stays free of module-API calls.
  int writeErr = 0;
  api->BeginNativeWait(api);
  while (total < len) {
    ssize_t written = write(masterFd, data + total, len - total);
    if (written < 0) {
      writeErr = 1;
      break;
    }
    if (written == 0) {
      writeErr = 2;
      break;
    }
    total += static_cast<size_t>(written);
  }
  api->EndNativeWait(api);
  if (writeErr == 1) {
    api->ThrowTypedError(api, "OSError", "pty.write: write failed");
    return api->MakeInt(0);
  }
  if (writeErr == 2) {
    api->ThrowTypedError(api, "OSError", "pty.write: write returned 0");
    return api->MakeInt(0);
  }

  return api->MakeInt(static_cast<long>(total));
}

// ========== PtyRead ==========

LangSlot PtyRead(LangModuleApi *api, LangSlot *args, int argc) {
  if (api->resumeContext != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->resumeContext);
    if (ctx->errorMsg != nullptr) {
      // Throw paths bypass the call-end sweep: free the context (and its
      // malloc'd message) before throwing -- copy into a std::string and
      // convert only at the throw boundary.
      std::string msg(ctx->errorMsg);
      PtyAsyncContextFree(ctx);
      api->ThrowTypedError(api, "OSError", msg.c_str());
      return api->MakeString("");
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      result = api->MakeString(ctx->resultStr);
    } else {
      result = api->MakeString("");
    }
    PtyAsyncContextFree(ctx);
    return result;
  }

  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  // Return buffered output drained by a prior wait() before reading new data.
  LangSlot drained = api->GetAttr(api, obj, "__drainedOutput");
  if (drained.type == LANG_SLOT_STRING && drained.value.strVal != nullptr && drained.value.strVal[0] != '\0') {
    api->SetAttr(api, obj, "__drainedOutput", api->MakeString(""));
    return api->MakeString(drained.value.strVal);
  }
  if (masterFd < 0) {
    api->ThrowTypedError(api, "OSError", "pty.read: PTY is not open");
    return api->MakeString("");
  }

  int timeoutMs = 1000;
  if (argc >= 1) {
    if (args[0].type != LANG_SLOT_INT) {
      api->ThrowTypedError(api, "TypeError", "pty.read: timeout must be an int");
      return api->MakeString("");
    }
    timeoutMs = static_cast<int>(args[0].value.intVal);
    if (timeoutMs < 0) {
      // Negative timeout: wait indefinitely for data.
      timeoutMs = -1;
    }
  }

  if (api->heapFrame == nullptr) {
    // Finalizer/embedder read: the poll can wait indefinitely with a
    // negative timeout - native wait point across the poll+read span (no-op
    // inside a running collect and off executors).
    char buf[kPtyBufSize];
    struct pollfd pfd;
    pfd.fd = masterFd;
    pfd.events = POLLIN;
    api->BeginNativeWait(api);
    int ret = PtyPollFd(&pfd, timeoutMs);
    api->EndNativeWait(api);
    if (ret < 0) {
      api->ThrowTypedError(api, "OSError", "pty.read: poll failed");
      return api->MakeString("");
    }
    if (ret > 0) {
      ssize_t n = read(masterFd, buf, sizeof(buf) - 1);
      if (n < 0) {
        if (errno == EIO) {
          // The slave side is gone (child exited): this is EOF on a pty
          // master, not an error - readers distinguish a dead peer from a
          // quiet one via poll(), so hand back an empty result.
          return api->MakeString("");
        }
        api->ThrowTypedError(api, "OSError", "pty.read: read failed");
        return api->MakeString("");
      }
      if (n > 0) {
        buf[n] = '\0';
        return api->MakeString(buf);
      }
    }
    return api->MakeString("");
  }

  CoroCompletionHub::Instance().Initialize(api);

  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    api->ThrowTypedError(api, "OSError", "pty.read: allocation failed");
    return api->MakeString("");
  }
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->masterFd = masterFd;
  ctx->timeoutMs = timeoutMs;

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        struct pollfd pfd;
        pfd.fd = pc->masterFd;
        pfd.events = POLLIN;
        int ret = PtyPollFd(&pfd, pc->timeoutMs);
        if (ret > 0) {
          ssize_t n = read(pc->masterFd, buf, sizeof(buf) - 1);
          if (n > 0) {
            buf[n] = '\0';
            pc->resultStr = strdup(buf);
          }
        } else if (ret < 0) {
          pc->errorMsg = strdup("pty.read: poll failed");
        }
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *pc = static_cast<PtyAsyncContext *>(c2);
            auto *api = static_cast<LangModuleApi *>(pc->langApi);
            api->CoroUnblock(api, pc->langCoro, pc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, PtyCoroContextCleanup);
  return api->MakeString("");
}

// ========== PtyPoll ==========
// Returns true when the child process is still alive, false when it has
// exited or has already been reaped by wait().

LangSlot PtyPoll(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  pid_t childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return api->MakeBool(0);  // already reaped
  }

  // Probe with waitid(WNOWAIT), not kill(pid, 0): kill succeeds for a
  // ZOMBIE too, so the exited-but-unreaped child was misreported as
  // alive. waitid without reaping leaves wait() able to collect the code.
  // EINTR retries the probe: an interrupted waitid must not be read as
  // "exited" (it would make the caller treat a live child as dead).
  siginfo_t si;
  memset(&si, 0, sizeof(si));
  int wr;
  do {
    wr = waitid(P_PID, childPid, &si, WEXITED | WNOHANG | WNOWAIT);
  } while (wr == -1 && errno == EINTR);
  if (wr == 0) {
    // si_pid != 0: an exit status is pending (zombie) -> exited.
    return api->MakeBool(si.si_pid == 0);  // si_pid == 0: still running
  }
  return api->MakeBool(0);  // ECHILD: no such child, already reaped
}

// ========== PtyPid ==========

LangSlot PtyPid(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  pid_t childPid = GetChildPid(api, obj);
  return api->MakeInt(static_cast<long>(childPid));
}

// ========== PtyWait ==========

LangSlot PtyWait(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  pid_t childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return api->MakeInt(-1);
  }

  int status = 0;
  // First try non-blocking reap. If the child already exited (common case when
  // the user drained output and sent an exit command), this returns immediately.
  pid_t r = waitpid(childPid, &status, WNOHANG);
  if (r == 0) {
    // Child still alive. On macOS, bash/dash/zsh started via forkpty often hang
    // in their exit path because they try to flush stdout to the slave pty whose
    // buffer is full (master not drained). Draining the master fd empties the
    // slave's output buffer, the stuck write completes, and the child can finish
    // exiting naturally.
    int masterFd = GetMasterFd(api, obj);
    if (masterFd >= 0) {
      // Drain pending output for up to ~15 seconds (monotonic deadline).
      // Buffer the drained data so a subsequent pty.read() can return it
      // (previously discarded, which was a surprising side effect).
      // The window must outlast a slow sanitizer teardown: a child whose
      // exit(0) teardown (LSan heap scan on a loaded machine) runs past the
      // window used to fall into the hangup fallback below and die by
      // SIGHUP milliseconds from a clean exit - exit status 0 became
      // 128+SIGHUP. Reaped children break out of the loop immediately, so
      // the longer bound only costs time in the wedged-child case the
      // fallback exists for. The deadline is monotonic-clock based and the
      // pacing is EINTR-safe: poll() is not auto-restarted on EINTR
      // (SA_RESTART does not cover it) and the host VM's signal activity
      // interrupts every call, so a naive 300 x 50ms poll loop collapses
      // to ~0ms and hangup-aborts children that are mid-teardown.
      std::string drained;
      char buf[4096];
      // The whole drain-and-reap sequence blocks inline on the calling
      // thread (a finalizer or an embedder context - coroutines take the
      // async path): hold a native wait point across the syscall sections;
      // the primitives no-op inside a running collect (the finalizer case)
      // and off executors.
      api->BeginNativeWait(api);
      // The drain window is a monotonic deadline, not an iteration count:
      // poll() is not auto-restarted on EINTR (SA_RESTART does not cover
      // it) and the host VM's signal activity interrupts every call, so a
      // naive 300 x 50ms poll loop collapses to ~0ms and hangup-aborts
      // children that are mid-teardown.
      double drainDeadline = PtyNowMs() + 15000.0;
      for (;;) {
        double remaining = drainDeadline - PtyNowMs();
        if (remaining <= 0) {
          break;
        }
        struct pollfd pfd;
        pfd.fd = masterFd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, remaining < 50 ? static_cast<int>(remaining) : 50);
        if (pr < 0 && errno == EINTR) {
          PtyPacedSleepMs(1);
          continue;
        }
        if (pr > 0 && (pfd.revents & POLLIN)) {
          while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
            ssize_t n = read(masterFd, buf, sizeof(buf));
            if (n <= 0) {
              break;
            }
            drained.append(buf, static_cast<size_t>(n));
          }
        }
        r = waitpid(childPid, &status, WNOHANG);
        if (r != 0) {
          break;
        }
        if (pr > 0 && (pfd.revents & (POLLHUP | POLLERR))) {
          // The child closed its slave fds (normal exit in progress) but is
          // still unreaped - its runtime teardown runs for tens of
          // milliseconds under sanitizers. The hangup makes poll return
          // IMMEDIATELY on every retry, so without a wait this loop burns
          // its whole 2s budget in microseconds and falls into the
          // last-resort close below: the master hangup then SIGHUPs a child
          // that is milliseconds from a clean exit(0), turning exit status
          // 0 into 128+SIGHUP. Poll-wait on the reaping cadence instead;
          // only a child still alive after the FULL window reaches the
          // hangup fallback, which is the wedged-child case it exists for.
          PtyPacedSleepMs(50);
        }
      }
      api->EndNativeWait(api);
      // Save drained output for a subsequent pty.read().
      if (!drained.empty()) {
        api->SetAttr(api, obj, "__drainedOutput", api->MakeString(drained.c_str()));
      }
      // If still alive after draining, close the master fd to force a hangup;
      // the child sees EIO on its writes and can finish exiting. This is a
      // last resort — the drain above is the primary unblock path.
      if (r == 0) {
        close(masterFd);
        api->SetAttr(api, obj, "__masterFd", api->MakeInt(-1));
        // Bounded wait: up to 3 seconds instead of blocking forever (the
        // child may ignore SIGHUP). EINTR-safe pacing: the deadline is
        // monotonic-clock based and the pacing retries EINTR.
        api->BeginNativeWait(api);
        double killDeadline = PtyNowMs() + 3000.0;
        for (;;) {
          r = waitpid(childPid, &status, WNOHANG);
          if (r != 0) {
            break;
          }
          if (PtyNowMs() >= killDeadline) {
            break;
          }
          PtyPacedSleepMs(50);
        }
        api->EndNativeWait(api);
        if (r == 0) {
          // Child still alive after SIGHUP + 3s — give up, don't hang.
          api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
          return api->MakeInt(-1);
        }
      }
    } else {
      // No master fd to drain - bounded wait (3 seconds, EINTR-safe).
      api->BeginNativeWait(api);
      double killDeadline = PtyNowMs() + 3000.0;
      for (;;) {
        r = waitpid(childPid, &status, WNOHANG);
        if (r != 0) {
          break;
        }
        if (PtyNowMs() >= killDeadline) {
          break;
        }
        PtyPacedSleepMs(50);
      }
      api->EndNativeWait(api);
      if (r == 0) {
        api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
        return api->MakeInt(-1);
      }
    }
  }

  if (r < 0) {
    api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
    return api->MakeInt(-1);
  }
  // Reap is one-shot: subsequent wait() returns -1, poll() returns false.
  api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));

  if (WIFEXITED(status)) {
    return api->MakeInt(WEXITSTATUS(status));
  }
  if (WIFSIGNALED(status)) {
    return api->MakeInt(128 + WTERMSIG(status));
  }
  return api->MakeInt(-1);
}

// ========== PtyKill ==========

LangSlot PtyKill(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  TerminateChild(api, obj);
  return api->MakeVoid();
}

// ========== PtyClose / PtyFinalize ==========

static LangSlot PtyFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  TerminateChild(api, obj);

  LangSlot fdSlot = api->GetAttr(api, obj, "__masterFd");
  if (fdSlot.type == LANG_SLOT_INT && fdSlot.value.intVal >= 0) {
    close(static_cast<int>(fdSlot.value.intVal));
    api->SetAttr(api, obj, "__masterFd", api->MakeInt(-1));
  }
  return api->MakeVoid();
}

LangSlot PtyClose(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  TerminateChild(api, obj);

  LangSlot fdSlot = api->GetAttr(api, obj, "__masterFd");
  if (fdSlot.type == LANG_SLOT_INT && fdSlot.value.intVal >= 0) {
    int masterFd = static_cast<int>(fdSlot.value.intVal);
    close(masterFd);
    api->SetAttr(api, obj, "__masterFd", api->MakeInt(-1));
  }

  return api->MakeVoid();
}

// ========== PtySetSize ==========

LangSlot PtySetSize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowTypedError(api, "OSError", "pty.setSize: PTY is not open");
    return api->MakeVoid();
  }

  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    api->ThrowTypedError(api, "TypeError", "pty.setSize: arguments must be (rows, cols)");
    return api->MakeVoid();
  }

  struct winsize ws;
  ws.ws_row = static_cast<unsigned short>(args[0].value.intVal);
  ws.ws_col = static_cast<unsigned short>(args[1].value.intVal);
  ws.ws_xpixel = 0;
  ws.ws_ypixel = 0;

  if (ioctl(masterFd, TIOCSWINSZ, &ws) != 0) {
    api->ThrowTypedError(api, "OSError", "pty.setSize: ioctl failed");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

// ========== PtyGetSize ==========

LangSlot PtyGetSize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowTypedError(api, "OSError", "pty.getSize: PTY is not open");
    return api->MakeDict(api);
  }

  struct winsize ws;
  if (ioctl(masterFd, TIOCGWINSZ, &ws) != 0) {
    // SPEC sec.12.3.11: a failed size query is an error, never a fake
    // default size.
    api->ThrowTypedError(api, "OSError", "pty.getSize: ioctl failed");
    return api->MakeDict(api);
  }
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(static_cast<long>(ws.ws_col)));
  api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(static_cast<long>(ws.ws_row)));
  return dict;
}

#endif  // _WIN32

// ========== PtyReadBytes (new: always returns bytes) ==========

LangSlot PtyReadBytes(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: extract result bytes and return (no decode)
  if (api->resumeContext != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->resumeContext);
    if (ctx->errorMsg != nullptr) {
      // Throw paths bypass the call-end sweep: free the context (and its
      // malloc'd message) before throwing -- copy into a std::string and
      // convert only at the throw boundary.
      std::string msg(ctx->errorMsg);
      PtyAsyncContextFree(ctx);
      api->ThrowTypedError(api, "OSError", msg.c_str());
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr && ctx->resultStrLen > 0) {
      result = api->MakeBytes(api, ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    PtyAsyncContextFree(ctx);
    return result;
  }

  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowTypedError(api, "OSError", "pty.readBytes: PTY is not open");
    return api->MakeBytes(api, "", 0);
  }

  int timeoutMs = 1000;
  if (argc >= 1) {
    if (args[0].type != LANG_SLOT_INT) {
      api->ThrowTypedError(api, "TypeError", "pty.readBytes: timeout must be an int");
      return api->MakeBytes(api, "", 0);
    }
    timeoutMs = static_cast<int>(args[0].value.intVal);
    if (timeoutMs < 0) {
      timeoutMs = -1;
    }
  }

  // Coroutine context: dispatch the blocking poll+read to the worker pool so
  // the event loop is not starved (parity with pty.read).
  if (api->heapFrame != nullptr) {
    CoroCompletionHub::Instance().Initialize(api);

    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
    if (ctx == nullptr) {
      api->ThrowTypedError(api, "OSError", "pty.readBytes: allocation failed");
      return api->MakeBytes(api, "", 0);
    }
    ctx->langCoro = api->heapFrame;
    ctx->langApi = api;
    ctx->masterFd = masterFd;
    ctx->timeoutMs = timeoutMs;

    BlockingWorkQueue::Instance().Submit({
      .func =
        [](void *c) {
          auto *pc = static_cast<PtyAsyncContext *>(c);
          char buf[kPtyBufSize];
          struct pollfd pfd;
          pfd.fd = pc->masterFd;
          pfd.events = POLLIN;
          int ret = PtyPollFd(&pfd, pc->timeoutMs);
          if (ret < 0) {
            pc->errorMsg = strdup("pty.readBytes: poll failed");
            return;
          }
          if (ret > 0) {
            ssize_t n = read(pc->masterFd, buf, sizeof(buf));
            if (n < 0) {
              if (errno == EIO) {
                // Slave side gone (child exited): EOF on a pty master, not
                // an error - an empty result lets the reader detect exit.
                return;
              }
              pc->errorMsg = strdup("pty.readBytes: read failed");
              return;
            }
            if (n > 0) {
              pc->resultStr = static_cast<char *>(malloc(static_cast<size_t>(n)));
              if (pc->resultStr != nullptr) {
                memcpy(pc->resultStr, buf, static_cast<size_t>(n));
                pc->resultStrLen = static_cast<int>(n);
              }
            }
          }
        },
      .ctx = ctx,
      .onComplete =
        [](void *c) {
          CoroCompletionHub::Instance().PostCompletion(
            [](void *c2) {
              auto *pc = static_cast<PtyAsyncContext *>(c2);
              auto *api2 = static_cast<LangModuleApi *>(pc->langApi);
              api2->CoroUnblock(api2, pc->langCoro, pc);
            },
            c);
        },
    });

    api->CoroBlockWithCleanup(api, ctx, PtyCoroContextCleanup);
    return api->MakeBytes(api, "", 0);
  }

  char buf[kPtyBufSize];
  struct pollfd pfd;
  pfd.fd = masterFd;
  pfd.events = POLLIN;
  int ret = PtyPollFd(&pfd, timeoutMs);
  if (ret < 0) {
    api->ThrowTypedError(api, "OSError", "pty.readBytes: poll failed");
    return api->MakeBytes(api, "", 0);
  }
  if (ret > 0) {
    ssize_t n = read(masterFd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EIO) {
        // Slave side gone (child exited): EOF on a pty master, not an
        // error - an empty result lets the reader detect exit.
        return api->MakeBytes(api, "", 0);
      }
      api->ThrowTypedError(api, "OSError", "pty.readBytes: read failed");
      return api->MakeBytes(api, "", 0);
    }
    if (n > 0) {
      return api->MakeBytes(api, buf, static_cast<size_t>(n));
    }
  }
  return api->MakeBytes(api, "", 0);
}

// ========== PtyFileno (new: return master fd) ==========

LangSlot PtyFileno(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    api->ThrowTypedError(api, "OSError", "pty.fileno: PTY is not open");
    return api->MakeInt(-1);
  }
  return api->MakeInt(static_cast<long>(masterFd));
}
