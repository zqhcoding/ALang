#include "posix_compat.h"
#ifndef _WIN32
#include "pty_adapter.h"
#include "pty_context.h"
#include "pty_util.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "process_options.h"
#include "json_escape.h"
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <cerrno>
#include <signal.h>
#include <unistd.h>
#include <ctime>
#include <cerrno>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }
static void PtyEmitEvent(LangModuleApi *api, const char *type, const std::string &details) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->EmitEvent != nullptr) {
    vmApi->EmitEvent(api, type, details.c_str());
  }
}
static std::mutex g_ptyAliveMutex;
static std::map<pid_t, std::weak_ptr<std::atomic<bool>>> g_ptyAlive;
static std::shared_ptr<std::atomic<bool>> PtyTrackAlive(pid_t pid) {
  auto state = std::make_shared<std::atomic<bool>>(true);
  std::lock_guard<std::mutex> lock(g_ptyAliveMutex);
  g_ptyAlive[pid] = state;
  return state;
}
static void PtyMarkDead(pid_t pid) {
  std::lock_guard<std::mutex> lock(g_ptyAliveMutex);
  auto it = g_ptyAlive.find(pid);
  if (it != g_ptyAlive.end()) {
    if (auto state = it->second.lock()) {
      state->store(false, std::memory_order_release);
    }
    g_ptyAlive.erase(it);
  }
}
static LangSlot PtyFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc);
static const int kPtyBufSize = 65536;
static const int kDefaultRows = 24;
static const int kDefaultCols = 80;
// Throw a typed pty error carrying .errno for syscall failures - the fs and
// os modules attach the same attribute, so consumers branch on it the same
// way. Validation and closed-pty failures keep the plain RaiseError
// shape (no syscall set errno for them).
static void RaisePtyErrnoError(LangModuleApi *api, const char *msg, int err) {
  LangSlot errnoVal = api->MakeInt(api, err);
  const char *names[] = {"errno"};
  LangSlot vals[] = {errnoVal};
  // The errno refines the class where a typed subclass exists (file opens),
  // so a missing stderr-file directory reports FileNotFoundError the same way
  // an fs.open would.
  const char *typeName = "OSError";
  if (err == ENOENT) {
    typeName = "FileNotFoundError";
  } else if (err == EACCES || err == EPERM) {
    typeName = "PermissionError";
  }
  RaiseErrEx(api, typeName, msg, names, vals, 1);
}
// Open the stderr redirection file for a spawn: create if missing, append.
// The parent opens it so an unusable path fails the spawn with a typed error
// instead of an opaque child exit status; the fd is inherited by the forked
// child, which dups it onto descriptor 2 before exec. Returns -1 after
// reporting the error.
static int PtyOpenStderrFile(LangModuleApi *api, const std::string &path) {
  if (api->policy != nullptr && api->policy->EnforceCapability != nullptr) {
    // A governed run must hold the fs.write grant for the redirection
    // target: the child writes there outside the script's own file calls,
    // so the call-boundary gate cannot judge it.
    api->policy->EnforceCapability(api, "fs.write", path.c_str());
  }
  int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0) {
    RaisePtyErrnoError(api, "pty.spawn: cannot open stderr file", errno);
    return -1;
  }
  return fd;
}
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
// Deadline of a read timeout on the VM clock: non-zero only when the VM
// runs under a host-driven virtual clock, where a read times out on virtual
// time and real time elapsed does not count.
static int64_t PtyVirtualDeadlineNs(LangModuleApi *api, int timeoutMs) {
  const LangPolicyApi *policy = api->policy;
  if (timeoutMs < 0 || policy == nullptr || policy->IsVirtualClock == nullptr || policy->IsVirtualClock(api) == 0 ||
      policy->MonotonicNowNs == nullptr) {
    return 0;
  }
  return policy->MonotonicNowNs(api) + static_cast<int64_t>(timeoutMs) * 1000000LL;
}

static bool PtyVirtualDeadlinePassed(LangModuleApi *api, int64_t deadlineNs) {
  const LangPolicyApi *policy = api->policy;
  return deadlineNs != 0 && policy->MonotonicNowNs(api) >= deadlineNs;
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
// resume path and the park release callback so
// VM shutdown can free contexts from coroutines abandoned in CORO_WAITING.
// The staged-wake release must precede the free (same protocol as the http
// module's context teardown): a staged (frame, ctx) wake entry keyed to
// this context would otherwise outlive it and replay against a recycled
// context address on a future park.
static void PtyAsyncContextFree(PtyAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  if (ctx->langCoro != nullptr && ctx->langApi != nullptr) {
    auto *api = static_cast<LangModuleApi *>(ctx->langApi);
    {
      api->coro->CancelWake(api, ctx->langCoro, ctx);
    }
    ctx->langCoro = nullptr;
  }
  free(ctx->resultStr);
  free(ctx->errorMsg);
  free(ctx->writeData);
  free(ctx->drainedOutput);
  free(ctx);
}
// Signal an in-flight pool write on this pty to stop draining. The write
// Wrap tags for the in-flight drain registrations. The addresses of these
// file-statics are unique per loaded module instance, so an Unwrap with them
// can only ever match this module's own bindings. Write and read use
// separate tags: one pty can have a drain and a pool read in flight at the
// same time (single slot per tag, symmetric to the old one-attr-per-side
// registration).
static uint64_t PtyWriteCtxTag() {
  static const char tagStorage = 0;
  return reinterpret_cast<uint64_t>(&tagStorage);
}
static uint64_t PtyReadCtxTag() {
  static const char tagStorage = 0;
  return reinterpret_cast<uint64_t>(&tagStorage);
}
// Register an in-flight drain on the pty object so the close/kill/terminate
// paths can flag it. Re-registration under the same tag replaces the
// previous binding (RemoveWrap first), matching the single-slot attr
// semantics this registration replaced. The binding carries no finalize: the
// drain context's lifetime is owned by the park cleanup and the completion
// path, which detach it before freeing.
static void PtyBindInFlightCtx(LangModuleApi *api, LangSlot obj, uint64_t tag, void *ctx) {
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = ctx;
  opts.tag = tag;
  void *dropped = nullptr;
  api->object->RemoveWrap(api, obj, tag, &dropped);
  api->object->Wrap(api, obj, &opts);
}
// Drop the in-flight registration BEFORE the context is freed: the binding
// must never name freed memory (a close racing this resume would flag a
// dead context otherwise).
static void PtyDetachInFlightCtx(LangModuleApi *api, LangSlot obj, uint64_t tag) {
  void *dropped = nullptr;
  api->object->RemoveWrap(api, obj, tag, &dropped);
}
// context is registered on the object for the duration of the park; close/
// kill/terminate paths flag it BEFORE closing the master fd so the drain
// stops at the next iteration boundary instead of racing the fd number into
// a recycled pty. Registration is single-slot: with concurrent writers only
// the latest registered drain is cancellable (the burst e2e harness and TUI
// drivers are single-writer; document, don't queue).
static void PtyCancelInFlightWrite(LangModuleApi *api, void *obj) {
  void *ptr = nullptr;
  if (api->object->Unwrap(api, LangSlotObject(obj), PtyWriteCtxTag(), &ptr) != LANG_OK || ptr == nullptr) {
    return;
  }
  static_cast<PtyAsyncContext *>(ptr)->cancelFlag.store(1, std::memory_order_relaxed);
}
// Cancel an in-flight pool READ on this pty (single-slot registration,
// symmetric to the write side). A parked poll/read holds the master's
// open-file description alive past close(), which delays the tty hangup a
// close relies on to unblock a stuck child - the read job must stop
// promptly when close/kill/terminate runs.
static void PtyCancelInFlightRead(LangModuleApi *api, void *obj) {
  void *ptr = nullptr;
  if (api->object->Unwrap(api, LangSlotObject(obj), PtyReadCtxTag(), &ptr) != LANG_OK || ptr == nullptr) {
    return;
  }
  static_cast<PtyAsyncContext *>(ptr)->cancelFlag.store(1, std::memory_order_relaxed);
}
// poll() paced by the VM clock: under a host-driven virtual clock the wait
// polls in short slices until data arrives or the virtual deadline passes;
// otherwise it is the real-time poll. Returns poll's verdict.
static int PtyPollTimed(LangModuleApi *api, struct pollfd *pfd, int timeoutMs, std::atomic<int> *cancelFlag) {
  const int64_t deadlineNs = PtyVirtualDeadlineNs(api, timeoutMs);
  if (deadlineNs == 0) {
    return PtyPollFd(pfd, timeoutMs);
  }
  for (;;) {
    if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed) != 0) {
      return 0;
    }
    const int ret = poll(pfd, 1, 0);
    if (ret != 0) {
      return ret;
    }
    if (PtyVirtualDeadlinePassed(api, deadlineNs)) {
      return 0;
    }
    PtyPacedSleepMs(1);
  }
}
// poll() with a cancellation escape: long and indefinite waits are sliced
// into ~50ms poll slices with a cancelFlag check between slices, so a
// close on another thread stops the pool job promptly and releases the fd
// description. Returns poll's verdict; a cancelled wait reports 0 (no
// data) - the resume path distinguishes the cancellation via cancelFlag.
static int PtyPollCancellable(struct pollfd *pfd, int timeoutMs, PtyAsyncContext *ctx) {
  if (ctx == nullptr || (timeoutMs >= 0 && timeoutMs <= 50)) {
    return PtyPollFd(pfd, timeoutMs);
  }
  double deadline = timeoutMs < 0 ? 0.0 : PtyNowMs() + timeoutMs;
  for (;;) {
    if (ctx->cancelFlag.load(std::memory_order_relaxed) != 0) {
      return 0;
    }
    double remaining = 50.0;
    if (timeoutMs >= 0) {
      remaining = deadline - PtyNowMs();
      if (remaining <= 0) {
        return 0;
      }
    }
    int slice = remaining < 50 ? (remaining < 1 ? 1 : static_cast<int>(remaining)) : 50;
    int ret = poll(pfd, 1, slice);
    if (ret != 0 || (ret < 0 && errno != EINTR)) {
      return ret;
    }
    // Slice elapsed or interrupted: re-check cancel and deadline.
  }
}
// Read-side poll of a parked pty read: paced by the VM clock under a
// host-driven virtual clock (the read times out on virtual time), the
// real-time cancellable poll otherwise.
static int PtyPollRead(struct pollfd *pfd, PtyAsyncContext *ctx) {
  auto *api = static_cast<LangModuleApi *>(ctx->langApi);
  if (PtyVirtualDeadlineNs(api, ctx->timeoutMs) != 0) {
    return PtyPollTimed(api, pfd, ctx->timeoutMs, &ctx->cancelFlag);
  }
  return PtyPollCancellable(pfd, ctx->timeoutMs, ctx);
}

// Park release callback (LangParkOpts::cleanup). VM shutdown invokes this
// for HeapFrames abandoned in CORO_WAITING state, freeing the
// PtyAsyncContext that would otherwise leak at process exit.
static void PtyCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  PtyAsyncContextFree(static_cast<PtyAsyncContext *>(info->ctx));
}
static int GetMasterFd(LangModuleApi *api, void *obj) {
  LangSlot fdSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), LANG_READ_HAND_OUT);
  if (fdSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<int>(fdSlot.value.intVal);
}
static pid_t GetChildPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), LANG_READ_HAND_OUT);
  if (pidSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<pid_t>(pidSlot.value.intVal);
}
// Drain a master fd until EOF/EIO/hangup, a quiet stretch, or the budget
// expires. Empties the tty output queue the slave-side writer is blocked
// on: a child can be SIGKILL-immune in an exit-path tty flush until the
// queue drains or the hangup lands, and the hangup waits for the LAST
// open-file-description reference (a pool reader parked in poll/read on
// this fd holds one past close()). Bytes read here are discard-only -
// TerminateChild runs on close semantics where the pending output is no
// longer consumed; a concurrent wait() drain simply competes for the data.
static void DrainMasterQuiet(int fd, double budgetMs) {
  char buf[4096];
  double deadline = PtyNowMs() + budgetMs;
  int quietSlices = 0;
  for (;;) {
    double remaining = deadline - PtyNowMs();
    if (remaining <= 0) {
      return;
    }
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int slice = remaining < 50 ? (remaining < 1 ? 1 : static_cast<int>(remaining)) : 50;
    int pr = poll(&pfd, 1, slice);
    if (pr < 0) {
      if (errno == EINTR) {
        continue;
      }
      return;
    }
    if (pr == 0) {
      // No event this slice: two quiet slices in a row mean the child is
      // exiting normally (nothing queued) - do not spend the whole budget.
      if (++quietSlices >= 2) {
        return;
      }
      continue;
    }
    quietSlices = 0;
    if (pfd.revents & (POLLHUP | POLLERR)) {
      return;
    }
    if (pfd.revents & POLLIN) {
      ssize_t n = read(fd, buf, sizeof(buf));
      if (n <= 0) {
        return;  // EOF/EIO: queue drained or the slave side is gone
      }
    }
  }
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
  PtyMarkDead(childPid);
  long pgid = 0;
  {
    LangSlot pgidSlot =
      api->Get(api, LangSlotObject(obj), api->MakeString(api, "__pgid", strlen("__pgid")), LANG_READ_HAND_OUT);
    if (pgidSlot.type == LANG_SLOT_INT) {
      pgid = static_cast<long>(pgidSlot.value.intVal);
    }
  }
  if (pgid > 0) {
    kill(static_cast<pid_t>(-pgid), SIGTERM);
  }
  kill(childPid, SIGTERM);
  PtyEmitEvent(api, "process_signal",
               "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"signal\":15,\"pty\":true}");
  // Fetch the attribute before entering the wait region: the wrapped span
  // must stay free of module-API calls (pure syscalls only). An in-flight
  // pool write on this pty is cancelled here, before any close below.
  int masterFd = GetMasterFd(api, obj);
  PtyCancelInFlightWrite(api, obj);
  PtyCancelInFlightRead(api, obj);
  int status = 0;
  bool reaped = false;
  bool closedMaster = false;
  api->vm->BeginNativeWait(api);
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
  api->vm->EndNativeWait(api);
  if (!reaped) {
    if (pgid > 0) {
      kill(static_cast<pid_t>(-pgid), SIGKILL);
    }
    kill(childPid, SIGKILL);
    PtyEmitEvent(api, "process_signal",
                 "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"signal\":9,\"pty\":true}");
    // A child stuck writing to a full pty slave cannot finish exiting (the
    // kernel holds it in the exit path until the write completes), so a
    // blocking reap below would wait forever. Two unblock levers, in
    // order: drain the master (empties the queue the child's exit-path
    // flush is stuck on) and close the master (hangup fails the stuck
    // write with EIO). The close only takes effect on the LAST
    // open-file-description reference - a pool reader parked in poll/read
    // holds one past close(), which is why the drain must precede it. The
    // fd number is re-read from the object attribute instead of using the
    // value captured before the grace loop: a concurrent close() (the
    // caller racing this teardown) closes the master and resets the
    // attribute, and a fresh spawn can then recycle the number for a
    // DIFFERENT pty - closing the stale number blindly would hang up that
    // unrelated master (observed: a fresh pty's first write failing EBADF
    // because the previous pty's late teardown closed its recycled fd).
    // When the attribute was already reset, the concurrent closer's own
    // close has hung the pty up and the stuck child is unblocked either
    // way.
    int currentFd = GetMasterFd(api, obj);
    if (currentFd >= 0 && currentFd == masterFd) {
      api->vm->BeginNativeWait(api);
      DrainMasterQuiet(currentFd, 1000.0);
      api->vm->EndNativeWait(api);
    }
    if (currentFd >= 0 && currentFd == masterFd) {
      close(currentFd);
      closedMaster = true;
    }
    // Bounded reap: WNOHANG deadline pacing instead of a blocking waitpid.
    // The blocking form is the VM-thread wedge face of the terminal-pane
    // teardown (every watchdog dump lands at its EINTR-retry check): a
    // child the SIGKILL cannot reach inside the kernel holds this thread
    // forever, SIGURG escalation only retries the same syscall, and the
    // coordinator never heartbeats again. A child still unreaped after the
    // deadline is left to the exit-time reaper instead of pinning the VM
    // thread; the object's pid/fd attributes are reset either way.
    api->vm->BeginNativeWait(api);
    double reapDeadline = PtyNowMs() + 3000.0;
    pid_t r = 0;
    for (;;) {
      r = waitpid(childPid, &status, WNOHANG);
      if (r != 0) {
        break;
      }
      if (PtyNowMs() >= reapDeadline) {
        break;
      }
      PtyPacedSleepMs(50);
    }
    api->vm->EndNativeWait(api);
    if (r == childPid) {
      reaped = true;
    }
  }
  if (reaped) {
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : (WIFSIGNALED(status) ? -WTERMSIG(status) : -1);
    PtyEmitEvent(api, "process_exit",
                 "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"exitCode\":" + std::to_string(code) +
                   ",\"source\":\"terminate\"}");
  } else {
    PtyEmitEvent(api, "process_reap_failed", "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + "}");
  }
  if (closedMaster) {
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
           LANG_SET_PUT);
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
      vmApi->UnregisterManagedProcess(api, static_cast<long>(childPid));
    }
  }
}
// ========== Process options helpers ==========
static std::string PtyBuildEnvValue(const ProcessLaunchOptions &opts, const char *name) {
  for (const auto &kv : opts.env) {
    if (kv.first == name) {
      return kv.second;
    }
  }
  if (opts.clearEnv) {
    return "";
  }
  const char *v = getenv(name);
  return v != nullptr ? v : "";
}
static std::string PtyResolveExecutable(const std::string &exe, const ProcessLaunchOptions &opts) {
  if (exe.find('/') != std::string::npos) {
    return exe;
  }
  std::string path = PtyBuildEnvValue(opts, "PATH");
  if (path.empty()) {
    path = "/usr/bin:/bin";
  }
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = path.find(':', start);
    std::string dir = end == std::string::npos ? path.substr(start) : path.substr(start, end - start);
    if (dir.empty()) {
      dir = ".";
    }
    std::string candidate = dir + "/" + exe;
    if (access(candidate.c_str(), X_OK) == 0) {
      return candidate;
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return exe;
}
static std::vector<std::string> PtyBuildEnvStrings(const ProcessLaunchOptions &opts, LangModuleApi *api) {
  std::vector<std::string> out;
  if (!opts.clearEnv) {
    extern char **environ;
    for (char **e = environ; e != nullptr && *e != nullptr; ++e) {
      std::string entry(*e);
      size_t eq = entry.find('=');
      if (eq == std::string::npos) {
        out.push_back(entry);
        continue;
      }
      const std::string name = entry.substr(0, eq);
      bool overridden = false;
      for (const auto &kv : opts.env) {
        if (kv.first == name) {
          overridden = true;
          break;
        }
      }
      if (!overridden) {
        out.push_back(entry);
      }
    }
    // A governed run hands a child only the host variables it may read.
    FilterInheritedEnv(out, MakeEnvInheritFilter(api));
  }
  for (const auto &kv : opts.env) {
    if (kv.second.empty() && opts.clearEnv) {
      // Empty values are still valid explicit entries.
    }
    out.push_back(kv.first + "=" + kv.second);
  }
  KeepInheritedPolicyEnv(out);
  return out;
}
// ========== PtySpawn ==========
LangSlot PtySpawn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "pty.spawn: first argument must be an array of strings");
    return api->MakeVoid(api);
  }
  int rows = kDefaultRows;
  int cols = kDefaultCols;
  int nextArg = 1;
  if (argc > nextArg) {
    // spawn validates like setSize: a non-int size is a TypeError (not a
    // silent default), and the effective pair must fit the window the
    // kernel accepts.
    if (args[nextArg].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "pty.spawn: rows must be an int");
      return api->MakeVoid(api);
    }
    rows = static_cast<int>(args[nextArg].value.intVal);
    ++nextArg;
  }
  if (argc > nextArg) {
    if (args[nextArg].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "pty.spawn: cols must be an int");
      return api->MakeVoid(api);
    }
    cols = static_cast<int>(args[nextArg].value.intVal);
    ++nextArg;
  }
  if (PtyValidateSizeRange(api, static_cast<long long>(rows), static_cast<long long>(cols)) != 0) {
    return api->MakeVoid(api);
  }
  std::vector<std::string> argv;
  if (BuildArgvFromList(api, &args[0], argv) != 0) {
    RaiseErr(api, "TypeError", "pty.spawn: argv must be a non-empty array of strings");
    return api->MakeVoid(api);
  }
  ProcessLaunchOptions opts;
  if (argc > nextArg) {
    if (!ParseProcessOptions(api, args[nextArg], &opts)) {
      return api->MakeVoid(api);
    }
    ++nextArg;
  }
  if (argc > nextArg) {
    RaiseErr(api, "TypeError", "pty.spawn: too many arguments");
    return api->MakeVoid(api);
  }
  if (opts.shell) {
    std::string command;
    for (size_t i = 0; i < argv.size(); ++i) {
      if (i > 0) {
        command += " ";
      }
      command += argv[i];
    }
    argv.clear();
    argv.push_back("/bin/sh");
    argv.push_back("-c");
    argv.push_back(command);
  }
  std::vector<std::string> envStrings = PtyBuildEnvStrings(opts, api);
  std::vector<char *> envp;
  envp.reserve(envStrings.size() + 1);
  for (auto &e : envStrings) {
    envp.push_back(const_cast<char *>(e.c_str()));
  }
  envp.push_back(nullptr);
  std::string resolvedExe = PtyResolveExecutable(argv[0], opts);
  struct winsize ws;
  ws.ws_row = static_cast<unsigned short>(rows);
  ws.ws_col = static_cast<unsigned short>(cols);
  ws.ws_xpixel = 0;
  ws.ws_ypixel = 0;
  // stderr redirection: with stderrFile the child's descriptor 2 opens the
  // file (create if missing, append) while stdin/stdout stay on the pseudo
  // terminal. The parent opens the file so an unusable path fails the spawn
  // with a typed error instead of an opaque child exit status.
  int stderrFd = -1;
  if (!opts.stderrFile.empty()) {
    stderrFd = PtyOpenStderrFile(api, opts.stderrFile);
    if (stderrFd < 0) {
      return api->MakeVoid(api);
    }
  }
  int masterFd;
  const rlim_t childFsLimit = ChildFsSizeLimit(api);
  pid_t childPid = forkpty(&masterFd, nullptr, nullptr, &ws);
  if (childPid == -1) {
    if (stderrFd >= 0) {
      close(stderrFd);
    }
    RaisePtyErrnoError(api, "pty.spawn: forkpty failed", errno);
    return api->MakeVoid(api);
  }
  if (childPid == 0) {
    if (stderrFd >= 0) {
      dup2(stderrFd, 2);
      if (stderrFd > 2) {
        close(stderrFd);
      }
    }
    if (!opts.cwd.empty() && chdir(opts.cwd.c_str()) != 0) {
      _exit(126);
    }
    if (opts.newProcessGroup) {
      setpgid(0, 0);
    }
    std::vector<char *> childArgv;
    childArgv.reserve(argv.size() + 1);
    for (auto &s : argv) {
      childArgv.push_back(const_cast<char *>(s.c_str()));
    }
    childArgv.push_back(nullptr);
    if (!ApplyChildFsSizeLimit(childFsLimit)) {
      _exit(126);
    }
    execve(resolvedExe.c_str(), childArgv.data(), envp.data());
    _exit(127);
  }
  if (stderrFd >= 0) {
    close(stderrFd);
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    close(masterFd);
    kill(childPid, SIGTERM);
    return api->MakeVoid(api);
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__masterFd", strlen("__masterFd")),
           api->MakeInt(api, static_cast<long>(masterFd)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__childPid", strlen("__childPid")),
           api->MakeInt(api, static_cast<long>(childPid)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__pgid", strlen("__pgid")),
           api->MakeInt(api, opts.newProcessGroup ? static_cast<long>(childPid) : 0), LANG_SET_PUT);
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
      vmApi->RegisterManagedProcess(api, static_cast<long>(childPid),
                                    opts.newProcessGroup ? static_cast<long>(childPid) : 0);
    }
    std::string argvJson = "[";
    for (size_t i = 0; i < argv.size(); ++i) {
      if (i > 0) {
        argvJson += ",";
      }
      argvJson += ModuleJsonString(argv[i]);
    }
    argvJson += "]";
    std::string details = "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"exe\":\"" +
                          ModuleJsonEscape(resolvedExe) + "\",\"argv\":" + argvJson + ",\"pty\":true}";
    PtyEmitEvent(api, "process_spawn", details);
  }
  auto alive = PtyTrackAlive(childPid);
  if (opts.timeoutMs > 0) {
    int timeoutMs = opts.timeoutMs;
    std::weak_ptr<std::atomic<bool>> weakAlive = alive;
    std::thread([childPid, timeoutMs, weakAlive]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
      auto state = weakAlive.lock();
      if (state == nullptr || !state->load(std::memory_order_acquire)) {
        return;
      }
      kill(-childPid, SIGKILL);
      kill(childPid, SIGKILL);
    }).detach();
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "write", strlen("write")),
           NewFn(api, PtyWrite, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "read", strlen("read")),
           NewFn(api, PtyRead, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "poll", strlen("poll")),
           NewFn(api, PtyPoll, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "pid", strlen("pid")),
           NewFn(api, PtyPid, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "wait", strlen("wait")),
           NewFn(api, PtyWait, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "kill", strlen("kill")),
           NewFn(api, PtyKill, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "close", strlen("close")),
           NewFn(api, PtyClose, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "setSize", strlen("setSize")),
           NewFn(api, PtySetSize, nullptr, 2, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "getSize", strlen("getSize")),
           NewFn(api, PtyGetSize, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readBytes", strlen("readBytes")),
           NewFn(api, PtyReadBytes, nullptr, -1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "fileno", strlen("fileno")),
           NewFn(api, PtyFileno, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, PtyFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  return obj;
}
// ========== PtyWrite ==========
LangSlot PtyWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume path: the parking call's return value is discarded by the VM
  // while the coroutine sits in CORO_WAITING; the wake re-enters here with
  // resumeContext set, and this call's return becomes the real result.
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    size_t total = ctx->writeTotal;
    int writeErr = ctx->writeErr;
    int writeErrno = ctx->writeErrno;
    // Drop the in-flight-write registration BEFORE freeing the context: the
    // binding must never name freed memory (a close racing this resume
    // would flag a dead context otherwise).
    PtyDetachInFlightCtx(api, api->Receiver(api), PtyWriteCtxTag());
    PtyAsyncContextFree(ctx);
    if (writeErr == 1) {
      std::string msg = "pty.write: write failed";
      if (writeErrno != 0) {
        msg += " (errno ";
        msg += std::to_string(writeErrno);
        msg += ": ";
        msg += strerror(writeErrno);
        msg += ")";
      }
      if (writeErrno != 0) {
        RaisePtyErrnoError(api, msg.c_str(), writeErrno);
      } else {
        RaiseErr(api, "OSError", msg.c_str());
      }
      return api->MakeInt(api, 0);
    }
    if (writeErr == 2) {
      RaiseErr(api, "OSError", "pty.write: write returned 0");
      return api->MakeInt(api, 0);
    }
    if (writeErr == 3) {
      RaiseErr(api, "OSError", "pty.write: pty closed during write");
      return api->MakeInt(api, 0);
    }
    return api->MakeInt(api, static_cast<long>(total));
  }
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    RaiseErr(api, "OSError", "pty: PTY is not open");
    return api->MakeVoid(api);
  }
  if (argc < 1 || (args[0].type != LANG_SLOT_STRING && args[0].type != LANG_SLOT_BYTES)) {
    RaiseErr(api, "TypeError", "pty.write: argument must be str or bytes");
    return api->MakeVoid(api);
  }
  const char *payload = nullptr;
  size_t len = 0;
  if (args[0].type == LANG_SLOT_STRING) {
    payload = args[0].value.strVal;
    len = LangSlotStrLen(&args[0]);
  } else {
    payload = ((LangBytesBuffer *)args[0].value.ptrVal)->data;
    len = ((LangBytesBuffer *)args[0].value.ptrVal)->len;
  }
  if (len == 0) {
    return api->MakeInt(api, 0);
  }
  // Coroutine context: the master fd is blocking, so a full pty input
  // buffer with a child that never reads would stall the executor thread
  // for an unbounded time inside this native call (observed: the burst e2e
  // harness wedged the VM thread in InstCallMethod -> PtyWrite until the
  // watchdog aborted with "VM thread heartbeat stall"). Dispatch the drain
  // to the blocking pool and park this coroutine - the same shape
  // pty.read/readBytes already use, with the pool completion probe keeping
  // the blocking pump non-quiescent for the watchdog for as long as the
  // write is in flight.
  if (api->coro->Frame(api) != nullptr) {
    CoroCompletionHub::Instance().Initialize(api);
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
    if (ctx == nullptr) {
      RaiseErr(api, "OSError", "pty.write: allocation failed");
      return api->MakeInt(api, 0);
    }
    ctx->langCoro = api->coro->Frame(api);
    ctx->langApi = api;
    ctx->masterFd = masterFd;
    // The payload must be copied out before the park: a parked frame's arg
    // slots have no lifetime guarantee across the wait.
    ctx->writeData = static_cast<char *>(malloc(len));
    if (ctx->writeData == nullptr) {
      PtyAsyncContextFree(ctx);
      RaiseErr(api, "OSError", "pty.write: allocation failed");
      return api->MakeInt(api, 0);
    }
    memcpy(ctx->writeData, payload, len);
    ctx->writeLen = len;
    // Register the in-flight write on the object so the close/kill/terminate
    // paths can flag the drain before they recycle the master fd (see the
    // cancelFlag notes in pty_context.h and PtyCancelInFlightWrite).
    PtyBindInFlightCtx(api, LangSlotObject(obj), PtyWriteCtxTag(), ctx);
    BlockingWorkQueue::Instance().Submit({
      .func =
        [](void *c) {
          auto *pc = static_cast<PtyAsyncContext *>(c);
          // Nonblocking slice loop. A blocking write() into a full pty with
          // a never-reading or freshly-killed child is not woken by the
          // slave hangup on every kernel (observed on Linux: the job sat in
          // the syscall forever and cancelFlag could never run), so each
          // iteration polls POLLOUT with a cancellation escape and writes
          // only when the buffer accepts data.
          int savedFlags = fcntl(pc->masterFd, F_GETFL, 0);
          if (savedFlags >= 0) {
            fcntl(pc->masterFd, F_SETFL, savedFlags | O_NONBLOCK);
          }
          size_t total = 0;
          while (total < pc->writeLen) {
            // Stop on a concurrent close/kill/terminate: it closed (or is
            // about to close) the master fd, whose number a fresh spawn can
            // then recycle - writing past this point would inject this
            // pty's payload into the replacement file.
            if (pc->cancelFlag.load(std::memory_order_relaxed) != 0) {
              pc->writeErr = 3;
              break;
            }
            struct pollfd pfd;
            pfd.fd = pc->masterFd;
            pfd.events = POLLOUT;
            int pret = PtyPollCancellable(&pfd, 100, pc);
            if (pc->cancelFlag.load(std::memory_order_relaxed) != 0) {
              pc->writeErr = 3;
              break;
            }
            if (pret < 0) {
              if (errno == EINTR) {
                continue;
              }
              pc->writeErr = 1;
              pc->writeErrno = errno;
              break;
            }
            if (pret == 0) {
              continue;  // timed-out slice: re-check the cancel flag, poll again
            }
            ssize_t written = write(pc->masterFd, pc->writeData + total, pc->writeLen - total);
            if (written < 0) {
              // Retry an interrupted write: the host VM's signal activity
              // (SIGURG preemption ticks) interrupts long writes, and
              // classifying EINTR as a failure would drop data silently.
              // EAGAIN/EWOULDBLOCK: the poll round raced a concurrent
              // drain of the buffer - poll again instead of failing.
              if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
              }
              pc->writeErr = 1;
              pc->writeErrno = errno;
              break;
            }
            if (written == 0) {
              pc->writeErr = 2;
              break;
            }
            total += static_cast<size_t>(written);
          }
          if (savedFlags >= 0) {
            fcntl(pc->masterFd, F_SETFL, savedFlags & ~O_NONBLOCK);
          }
          pc->writeTotal = total;
        },
      .ctx = ctx,
      .onComplete =
        [](void *c) {
          CoroCompletionHub::Instance().PostCompletion(
            [](void *c2) {
              auto *pc = static_cast<PtyAsyncContext *>(c2);
              auto *api2 = static_cast<LangModuleApi *>(pc->langApi);
              LangWakeOpts wakeOpts{};
              wakeOpts.structSize = sizeof(LangWakeOpts);
              wakeOpts.frame = pc->langCoro;
              wakeOpts.ioContext = pc;
              int delivered = LANG_WAKE_REJECTED;
              api2->coro->Wake(api2, &wakeOpts, &delivered);
            },
            c);
        },
    });
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = PtyCoroContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
    return api->MakeInt(api, 0);
  }
  // Finalizer/embedder context: the write drains inline on the calling
  // thread inside a native wait point (a no-op inside a running collect
  // and off executors), mirroring pty.read's finalizer path. Error
  // classification happens after EndNativeWait - the wrapped region stays
  // free of module-API calls.
  size_t total = 0;
  int writeErr = 0;
  int writeErrno = 0;
  api->vm->BeginNativeWait(api);
  while (total < len) {
    ssize_t written = write(masterFd, payload + total, len - total);
    if (written < 0) {
      // Retry an interrupted write (see the pool path above).
      if (errno == EINTR) {
        continue;
      }
      writeErr = 1;
      writeErrno = errno;
      break;
    }
    if (written == 0) {
      writeErr = 2;
      break;
    }
    total += static_cast<size_t>(written);
  }
  api->vm->EndNativeWait(api);
  if (writeErr == 1) {
    std::string msg = "pty.write: write failed";
    if (writeErrno != 0) {
      msg += " (errno ";
      msg += std::to_string(writeErrno);
      msg += ": ";
      msg += strerror(writeErrno);
      msg += ")";
      RaisePtyErrnoError(api, msg.c_str(), writeErrno);
    } else {
      RaiseErr(api, "OSError", msg.c_str());
    }
    return api->MakeInt(api, 0);
  }
  if (writeErr == 2) {
    RaiseErr(api, "OSError", "pty.write: write returned 0");
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long>(total));
}
// ========== PtyRead ==========
LangSlot PtyRead(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    // Drop the in-flight-read registration BEFORE freeing the context: the
    // binding must never name freed memory (a close racing this resume
    // would flag a dead context otherwise).
    PtyDetachInFlightCtx(api, api->Receiver(api), PtyReadCtxTag());
    if (ctx->errorMsg != nullptr) {
      // Copy the message out, free the context (and its malloc'd message),
      // then report; the boundary raises the typed error after this returns.
      std::string msg(ctx->errorMsg);
      int readErrno = ctx->readErrno;
      PtyAsyncContextFree(ctx);
      if (readErrno != 0) {
        RaisePtyErrnoError(api, msg.c_str(), readErrno);
      } else {
        RaiseErr(api, "OSError", msg.c_str());
      }
      return api->MakeString(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      // NUL contract and UTF-8 carry-over both handled by the shared
      // string assembly (pending + chunk -> clean text, residual kept).
      result = PtyMakeReadString(api, LangReceiverPtr(api), ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeString(api, "", 0);
    }
    PtyAsyncContextFree(ctx);
    return result;
  }
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int masterFd = GetMasterFd(api, obj);
  // Return buffered output drained by a prior wait() before reading new data.
  // A bytes-form buffer means the drained output carries NULs: refuse WITHOUT
  // clearing the attribute so a readBytes call can still recover the data.
  LangSlot drained = api->Get(api, LangSlotObject(obj),
                              api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")), LANG_READ_HAND_OUT);
  if (drained.type == LANG_SLOT_BYTES && drained.value.ptrVal != nullptr) {
    RaiseErr(api, "ValueError", "pty.read: drained output contains NUL bytes (use readBytes)");
    return api->MakeString(api, "", 0);
  }
  if (drained.type == LANG_SLOT_STRING && drained.value.strVal != nullptr && drained.value.strVal[0] != '\0') {
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
             api->MakeString(api, "", 0), LANG_SET_PUT);
    // Same reassembly as chunk reads: the drain itself can end mid-sequence.
    return PtyMakeReadString(api, obj, drained.value.strVal, strlen(drained.value.strVal));
  }
  if (masterFd < 0) {
    RaiseErr(api, "OSError", "pty.read: PTY is not open");
    return api->MakeString(api, "", 0);
  }
  int timeoutMs = 1000;
  if (argc >= 1) {
    if (args[0].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "pty.read: timeout must be an int");
      return api->MakeString(api, "", 0);
    }
    // Range check BEFORE the cast: a truncating cast turns 2^32 into 0
    // (instant empty return) and 2^31 into a negative (infinite wait) -
    // both contradict the documented contract for non-negative timeouts.
    if (args[0].value.intVal > 2147483647LL) {
      RaiseErr(api, "ValueError", "pty.read: timeout out of range (max 2147483647)");
      return api->MakeString(api, "", 0);
    }
    timeoutMs = static_cast<int>(args[0].value.intVal);
    if (timeoutMs < 0) {
      // Negative timeout: wait indefinitely for data.
      timeoutMs = -1;
    }
  }
  if (api->coro->Frame(api) == nullptr) {
    // Finalizer/embedder read: the poll can wait indefinitely with a
    // negative timeout - native wait point across the poll+read span (no-op
    // inside a running collect and off executors).
    char buf[kPtyBufSize];
    struct pollfd pfd;
    pfd.fd = masterFd;
    pfd.events = POLLIN;
    api->vm->BeginNativeWait(api);
    int ret = PtyPollTimed(api, &pfd, timeoutMs, nullptr);
    api->vm->EndNativeWait(api);
    if (ret < 0) {
      RaisePtyErrnoError(api, "pty.read: poll failed", errno);
      return api->MakeString(api, "", 0);
    }
    if (ret > 0) {
      ssize_t n = read(masterFd, buf, sizeof(buf) - 1);
      if (n < 0) {
        if (errno == EIO) {
          // The slave side is gone (child exited): this is EOF on a pty
          // master, not an error - readers distinguish a dead peer from a
          // quiet one via poll(), so hand back an empty result.
          return api->MakeString(api, "", 0);
        }
        RaisePtyErrnoError(api, "pty.read: read failed", errno);
        return api->MakeString(api, "", 0);
      }
      if (n > 0) {
        // Same reassembly contract as the coroutine path (the embedder/
        // finalizer read shares the pending carry-over).
        return PtyMakeReadString(api, obj, buf, static_cast<size_t>(n));
      }
    }
    return api->MakeString(api, "", 0);
  }
  CoroCompletionHub::Instance().Initialize(api);
  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    RaiseErr(api, "OSError", "pty.read: allocation failed");
    return api->MakeString(api, "", 0);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->masterFd = masterFd;
  ctx->cancelFlag.store(0, std::memory_order_relaxed);
  ctx->timeoutMs = timeoutMs;
  // Register the in-flight read on the object so the close/kill/terminate
  // paths can flag it: a pool poll parked past close() holds the master's
  // open-file description and delays the tty hangup (see
  // PtyCancelInFlightRead). Single slot, symmetric to the write side.
  PtyBindInFlightCtx(api, LangSlotObject(obj), PtyReadCtxTag(), ctx);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        struct pollfd pfd;
        pfd.fd = pc->masterFd;
        pfd.events = POLLIN;
        int ret = PtyPollRead(&pfd, pc);
        if (ret > 0) {
          ssize_t n = read(pc->masterFd, buf, sizeof(buf) - 1);
          if (n > 0) {
            // Length-preserving copy WITH a terminator: the NUL judgment
            // happens on the VM thread at resume (memchr over resultStrLen,
            // which excludes the terminator), and the string result is
            // staged through MakeString, whose strlen must land exactly on
            // the terminator - an unterminated buffer would read past the
            // allocation and glue heap bytes onto the capture.
            pc->resultStr = static_cast<char *>(malloc(static_cast<size_t>(n) + 1));
            if (pc->resultStr != nullptr) {
              memcpy(pc->resultStr, buf, static_cast<size_t>(n));
              pc->resultStr[n] = '\0';
              pc->resultStrLen = static_cast<int>(n);
            }
          }
        } else if (ret < 0) {
          pc->readErrno = errno;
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
            LangWakeOpts wakeOpts{};
            wakeOpts.structSize = sizeof(LangWakeOpts);
            wakeOpts.frame = pc->langCoro;
            wakeOpts.ioContext = pc;
            int delivered = LANG_WAKE_REJECTED;
            api->coro->Wake(api, &wakeOpts, &delivered);
          },
          c);
      },
  });
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    parkOpts.cleanup = PtyCoroContextCleanup;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      // A nested-native park refusal: the pending RuntimeError is raised at
      // the call boundary; return MakeVoid without further VM calls.
      return api->MakeVoid(api);
    }
  }
  return api->MakeString(api, "", 0);
}
// ========== PtyPoll ==========
// Returns true when the child process is still alive, false when it has
// exited or has already been reaped by wait().
LangSlot PtyPoll(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  pid_t childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return api->MakeBool(api, 0);  // already reaped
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
    return api->MakeBool(api, si.si_pid == 0);  // si_pid == 0: still running
  }
  return api->MakeBool(api, 0);  // ECHILD: no such child, already reaped
}
// ========== PtyPid ==========
LangSlot PtyPid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  pid_t childPid = GetChildPid(api, obj);
  return api->MakeInt(api, static_cast<long>(childPid));
}
// ========== PtyWait ==========
// One non-blocking probe that observes the child's exit without reaping it
// (WNOWAIT keeps the pid allocated until the final reap, so the group kill
// of the wait endpoint cannot reach an unrelated process that received the
// same number). Returns 1 exited, 0 alive, -1 reaped elsewhere.
static int PtyProbeExited(pid_t childPid) {
  siginfo_t info;
  memset(&info, 0, sizeof(info));
  if (waitid(P_PID, childPid, &info, WEXITED | WNOWAIT | WNOHANG) != 0) {
    return -1;
  }
  return info.si_pid == childPid ? 1 : 0;
}

// Terminates what is left of a governed run's managed group and reaps the
// child. The leader may already have exited unreaped or still be alive; an
// unreaped (zombie) leader keeps its pid allocated, so the group id cannot
// belong to an unrelated process, and a still-alive child dies with the
// group SIGKILL it is part of.
static pid_t PtyReapWithGroupKill(int childPid, int pgid, bool governed, int *status) {
  if (governed && pgid > 0) {
    kill(static_cast<pid_t>(-pgid), SIGKILL);
  }
  for (;;) {
    const pid_t r = waitpid(static_cast<pid_t>(childPid), status, 0);
    if (r == static_cast<pid_t>(childPid) || (r < 0 && errno != EINTR)) {
      return r;
    }
  }
}

// wait() blocking core: first try a non-blocking reap, then drain the master
// fd for up to ~15s so a child stuck flushing its exit-path write can finish
// (polling the reaper as long as the child lives); with no master fd to
// drain, fall back to a bounded 3s reap. Pure syscalls only - safe on a
// BlockingWorkQueue pool thread, where the native wait points no-op; on the
// synchronous inline path they register the sections for the GC safepoint
// quorum. Results land in the context; a VM thread applies the object
// attributes afterwards (PtyWaitApplyResult).
static void PtyWaitWorker(PtyAsyncContext *ctx) {
  auto *api = static_cast<LangModuleApi *>(ctx->langApi);
  pid_t childPid = static_cast<pid_t>(ctx->waitChildPid);
  int masterFd = ctx->waitMasterFd;
  int status = 0;
  std::string drained;
  // First probe without reaping. If the child already exited (common case when
  // the user drained output and sent an exit command), this returns immediately.
  pid_t r = 0;
  int probe = PtyProbeExited(childPid);
  if (probe == 1) {
    r = childPid;
  } else if (probe < 0) {
    r = -1;
  }
  if (r == 0 && masterFd >= 0) {
    // Child still alive. On macOS, bash/dash/zsh started via forkpty often hang
    // in their exit path because they try to flush stdout to the slave pty whose
    // buffer is full (master not drained). Draining the master fd empties the
    // slave's output buffer, the stuck write completes, and the child can finish
    // exiting naturally. The window must outlast a slow sanitizer teardown: a
    // child whose exit(0) teardown (LSan heap scan on a loaded machine) runs past
    // the window used to fall into the hangup fallback below and die by SIGHUP
    // milliseconds from a clean exit - exit status 0 became 128+SIGHUP. Exited
    // children break out of the loop immediately, so the longer bound only costs
    // time in the wedged-child case the fallback exists for. The deadline is
    // monotonic-clock based and the pacing is EINTR-safe: poll() is not
    // auto-restarted on EINTR (SA_RESTART does not cover it) and the host VM's
    // signal activity interrupts every call, so a naive 300 x 50ms poll loop
    // collapses to ~0ms and hangup-aborts children that are mid-teardown.
    char buf[4096];
    api->vm->BeginNativeWait(api);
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
          ssize_t nread = read(masterFd, buf, sizeof(buf));
          if (nread <= 0) {
            break;
          }
          drained.append(buf, static_cast<size_t>(nread));
        }
      }
      probe = PtyProbeExited(childPid);
      if (probe != 0) {
        r = probe == 1 ? childPid : -1;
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
    api->vm->EndNativeWait(api);
  }
  if (r == 0 && masterFd < 0) {
    // No master fd to drain - bounded wait (3 seconds, EINTR-safe).
    api->vm->BeginNativeWait(api);
    double killDeadline = PtyNowMs() + 3000.0;
    for (;;) {
      probe = PtyProbeExited(childPid);
      if (probe != 0) {
        r = probe == 1 ? childPid : -1;
        break;
      }
      if (PtyNowMs() >= killDeadline) {
        break;
      }
      PtyPacedSleepMs(50);
    }
    api->vm->EndNativeWait(api);
  }
  // Save drained output for a subsequent pty.read(). Length-preserving copy:
  // terminal output may carry NUL bytes (control sequences), and a strdup
  // here would truncate them away before any reader sees the data.
  if (!drained.empty()) {
    ctx->drainedOutputLen = static_cast<int>(drained.size());
    ctx->drainedOutput = static_cast<char *>(malloc(drained.size() + 1));
    if (ctx->drainedOutput != nullptr) {
      memcpy(ctx->drainedOutput, drained.data(), drained.size());
      ctx->drainedOutput[drained.size()] = '\0';
    } else {
      ctx->drainedOutputLen = 0;
    }
  }
  if (r == childPid) {
    // The wait endpoint reclaims the whole managed group before the final
    // reap: a governed run must not leave the child's background descendants
    // behind, and the unreaped leader keeps its pid allocated while the
    // group dies, so the group id cannot belong to an unrelated process.
    const pid_t rr = PtyReapWithGroupKill(ctx->waitChildPid, ctx->waitPgid, ctx->waitGoverned != 0, &status);
    if (rr == childPid) {
      ctx->waitState = 1;
      ctx->waitStatus = status;
    } else {
      ctx->waitState = 2;  // reaped elsewhere meanwhile
    }
  } else if (r == 0) {
    ctx->waitState = 0;  // still alive: the resume hangs up and bounded-reaps
  } else {
    ctx->waitState = 2;  // ECHILD: reaped elsewhere (e.g. a concurrent kill)
  }
}
// Apply wait() results on a VM thread: save drained output for a subsequent
// pty.read(), run the hangup fallback for a child still alive after the drain
// window, reset the one-shot attributes, and decode the final exit status.
static int PtyWaitApplyResult(LangModuleApi *api, void *obj, PtyAsyncContext *ctx) {
  if (ctx->waitChildPid > 0) {
    PtyMarkDead(static_cast<pid_t>(ctx->waitChildPid));
  }
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr && ctx->waitChildPid > 0) {
      vmApi->UnregisterManagedProcess(api, static_cast<long>(ctx->waitChildPid));
    }
  }
  if (ctx->waitState == 2) {
    PtyEmitEvent(api, "process_reap_failed",
                 "{\"pid\":" + std::to_string(ctx->waitChildPid) + ",\"reason\":\"ECHILD\"}");
  }
  if (ctx->drainedOutput != nullptr) {
    // Bytes form when the drained output carries NULs (a string slot cannot
    // preserve them): pty.read refuses the NUL-bearing form with a pointer
    // to readBytes, and readBytes hands the raw bytes back.
    if (ctx->drainedOutputLen > 0 &&
        memchr(ctx->drainedOutput, '\0', static_cast<size_t>(ctx->drainedOutputLen)) != nullptr) {
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
               api->MakeBytes(api, ctx->drainedOutput, static_cast<size_t>(ctx->drainedOutputLen)), LANG_SET_PUT);
    } else {
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
               MkStr(api, ctx->drainedOutput), LANG_SET_PUT);
    }
  }
  int status = ctx->waitStatus;
  if (ctx->waitState == 0) {
    // If still alive after draining, close the master fd to force a hangup;
    // the child sees EIO on its writes and can finish exiting. This is a
    // last resort - the drain above is the primary unblock path. The in-
    // flight pool read is cancelled first (it holds an open-file
    // description past the close and would delay the hangup), and the fd
    // number is re-read from the object attribute: the drain window above
    // lasts up to 15s, long enough for a concurrent close() to free the
    // number and a fresh spawn to recycle it for a different pty - closing
    // the stale number blindly would hang up that unrelated master. When
    // the attribute was already reset, the concurrent closer's own close
    // has hung the pty up.
    PtyCancelInFlightRead(api, obj);
    int currentFd = GetMasterFd(api, obj);
    if (currentFd >= 0 && currentFd == ctx->waitMasterFd) {
      close(currentFd);
    }
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    // Bounded wait for the hangup to take effect: up to 3 seconds instead of
    // blocking forever (the child may ignore SIGHUP). The probes observe the
    // exit without reaping, so the pid stays allocated while the group is
    // reclaimed. EINTR-safe pacing: the deadline is monotonic-clock based
    // and the pacing retries EINTR.
    api->vm->BeginNativeWait(api);
    const pid_t childPid = static_cast<pid_t>(ctx->waitChildPid);
    double killDeadline = PtyNowMs() + 3000.0;
    int probe = PtyProbeExited(childPid);
    while (probe == 0 && PtyNowMs() < killDeadline) {
      PtyPacedSleepMs(50);
      probe = PtyProbeExited(childPid);
    }
    pid_t r = 0;
    if (probe == 1) {
      // The wait endpoint reclaims the whole managed group before the final
      // reap; the unreaped leader keeps its pid allocated while the group
      // dies, so the group id cannot belong to an unrelated process.
      if (ctx->waitGoverned != 0 && ctx->waitPgid > 0) {
        kill(static_cast<pid_t>(-ctx->waitPgid), SIGKILL);
      }
      double reapDeadline = PtyNowMs() + 2000.0;
      for (;;) {
        r = waitpid(childPid, &status, WNOHANG);
        if (r != 0) {
          break;
        }
        if (PtyNowMs() >= reapDeadline) {
          break;
        }
        PtyPacedSleepMs(50);
      }
    } else if (probe == 0) {
      // Child still alive after SIGHUP + 3s: escalate to SIGKILL (the
      // abandon shape must not strand the child with a handle that lost
      // its disposal ability - the old code cleared __childPid here,
      // making kill()/close()/finalizer all no-ops on a live process).
      // The group SIGKILL covers the child and its background descendants.
      if (ctx->waitGoverned != 0 && ctx->waitPgid > 0) {
        kill(static_cast<pid_t>(-ctx->waitPgid), SIGKILL);
      }
      kill(childPid, SIGKILL);
      double reapDeadline = PtyNowMs() + 2000.0;
      for (;;) {
        r = waitpid(childPid, &status, WNOHANG);
        if (r != 0) {
          break;
        }
        if (PtyNowMs() >= reapDeadline) {
          break;
        }
        PtyPacedSleepMs(50);
      }
      if (r == 0) {
        // SIGKILL-immune (stuck in an uninterruptible kernel section):
        // KEEP the pid on the object so kill()/close()/finalizer keep
        // retrying, and report the same "no exit code yet" result a live
        // child would. Distinguishable from the reaped -1 via poll().
        api->vm->EndNativeWait(api);
        return -1;
      }
    } else {
      api->vm->EndNativeWait(api);
      // Reaped elsewhere between the worker and this resume: no exit event
      // is owed by this wait.
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")),
               api->MakeInt(api, -1), LANG_SET_PUT);
      PtyEmitEvent(api, "process_reap_failed",
                   "{\"pid\":" + std::to_string(ctx->waitChildPid) + ",\"reason\":\"ECHILD\"}");
      return -1;
    }
    api->vm->EndNativeWait(api);
  } else if (ctx->waitState == 2) {
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    return -1;
  }
  // Reap is one-shot: subsequent wait() returns -1, poll() returns false.
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
           LANG_SET_PUT);
  int exitCode = -1;
  if (WIFEXITED(status)) {
    exitCode = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    exitCode = 128 + WTERMSIG(status);
  }
  PtyEmitEvent(api, "process_exit",
               "{\"pid\":" + std::to_string(ctx->waitChildPid) + ",\"exitCode\":" + std::to_string(exitCode) +
                 ",\"source\":\"wait\"}");
  return exitCode;
}
LangSlot PtyWait(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  // Resume: apply the worker's results and return the exit status.
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    int code = PtyWaitApplyResult(api, obj, ctx);
    PtyAsyncContextFree(ctx);
    return api->MakeInt(api, code);
  }
  pid_t childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return api->MakeInt(api, -1);
  }
  // Cancel an in-flight pool write on this pty before draining: a
  // VM-thread attribute read, done before any native wait section.
  PtyCancelInFlightWrite(api, obj);
  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    RaiseErr(api, "OSError", "wait: allocation failed");
    return api->MakeInt(api, -1);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->waitChildPid = static_cast<int>(childPid);
  ctx->waitMasterFd = GetMasterFd(api, obj);
  {
    LangSlot pgidSlot =
      api->Get(api, LangSlotObject(obj), api->MakeString(api, "__pgid", strlen("__pgid")), LANG_READ_HAND_OUT);
    ctx->waitPgid = pgidSlot.type == LANG_SLOT_INT ? static_cast<int>(pgidSlot.value.intVal) : 0;
    const LangPolicyApi *vmApi = api->policy;
    ctx->waitGoverned = vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0 ? 1 : 0;
  }
  if (api->coro->Frame(api) != nullptr) {
    // Coroutine context: the drain window runs up to ~15s, which would
    // freeze the event loop and every other coroutine. Dispatch the
    // blocking core to the pool and park (the pty.read/write shape);
    // the hangup fallback left in PtyWaitApplyResult only runs for a
    // child still alive after the full drain (typically milliseconds,
    // bounded at 3s for a wedged child that ignores SIGHUP).
    CoroCompletionHub::Instance().Initialize(api);
    BlockingWorkQueue::Instance().Submit({
      .func = [](void *c) { PtyWaitWorker(static_cast<PtyAsyncContext *>(c)); },
      .ctx = ctx,
      .onComplete =
        [](void *c) {
          CoroCompletionHub::Instance().PostCompletion(
            [](void *c2) {
              auto *pc = static_cast<PtyAsyncContext *>(c2);
              auto *api2 = static_cast<LangModuleApi *>(pc->langApi);
              LangWakeOpts wakeOpts{};
              wakeOpts.structSize = sizeof(LangWakeOpts);
              wakeOpts.frame = pc->langCoro;
              wakeOpts.ioContext = pc;
              int delivered = LANG_WAKE_REJECTED;
              api2->coro->Wake(api2, &wakeOpts, &delivered);
            },
            c);
        },
    });
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = PtyCoroContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
    return api->MakeInt(api, -1);
  }
  // Finalizer/embedder context: run the blocking core inline on the calling
  // thread (the native wait points inside the worker register the sections
  // for the GC safepoint quorum; they no-op off executors).
  PtyWaitWorker(ctx);
  int code = PtyWaitApplyResult(api, obj, ctx);
  PtyAsyncContextFree(ctx);
  return api->MakeInt(api, code);
}
// ========== PtyKill ==========
LangSlot PtyKill(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  TerminateChild(api, obj);
  return api->MakeVoid(api);
}
// ========== PtyClose / PtyFinalize ==========
static LangSlot PtyFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  PtyCancelInFlightWrite(api, obj);
  TerminateChild(api, obj);
  LangSlot fdSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), LANG_READ_HAND_OUT);
  if (fdSlot.type == LANG_SLOT_INT && fdSlot.value.intVal >= 0) {
    close(static_cast<int>(fdSlot.value.intVal));
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
  return api->MakeVoid(api);
}
LangSlot PtyClose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  PtyCancelInFlightWrite(api, obj);
  TerminateChild(api, obj);
  LangSlot fdSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), LANG_READ_HAND_OUT);
  if (fdSlot.type == LANG_SLOT_INT && fdSlot.value.intVal >= 0) {
    int masterFd = static_cast<int>(fdSlot.value.intVal);
    close(masterFd);
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__masterFd", strlen("__masterFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
  return api->MakeVoid(api);
}
// ========== PtySetSize ==========
LangSlot PtySetSize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    RaiseErr(api, "OSError", "pty.setSize: PTY is not open");
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "pty.setSize: arguments must be (rows, cols)");
    return api->MakeVoid(api);
  }
  if (PtyValidateSizeRange(api, args[0].value.intVal, args[1].value.intVal) != 0) {
    return api->MakeVoid(api);
  }
  struct winsize ws;
  ws.ws_row = static_cast<unsigned short>(args[0].value.intVal);
  ws.ws_col = static_cast<unsigned short>(args[1].value.intVal);
  ws.ws_xpixel = 0;
  ws.ws_ypixel = 0;
  if (ioctl(masterFd, TIOCSWINSZ, &ws) != 0) {
    RaisePtyErrnoError(api, "pty.setSize: ioctl failed", errno);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// ========== PtyGetSize ==========
LangSlot PtyGetSize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    RaiseErr(api, "OSError", "pty.getSize: PTY is not open");
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  struct winsize ws;
  if (ioctl(masterFd, TIOCGWINSZ, &ws) != 0) {
    // a failed size query is an error, never a fake
    // default size.
    RaisePtyErrnoError(api, "pty.getSize: ioctl failed", errno);
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "cols"), api->MakeInt(api, static_cast<long>(ws.ws_col)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "rows"), api->MakeInt(api, static_cast<long>(ws.ws_row)), LANG_SET_PUT);
  return dict;
}
#endif  // _WIN32
// ========== PtyReadBytes (new: always returns bytes) ==========
LangSlot PtyReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: extract result bytes and return (no decode)
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    // Drop the in-flight-read registration BEFORE freeing the context: the
    // binding must never name freed memory (a close racing this resume
    // would flag a dead context otherwise).
    PtyDetachInFlightCtx(api, api->Receiver(api), PtyReadCtxTag());
    if (ctx->errorMsg != nullptr) {
      // Copy the message out, free the context (and its malloc'd message),
      // then report; the boundary raises the typed error after this returns.
      std::string msg(ctx->errorMsg);
      int readErrno = ctx->readErrno;
      PtyAsyncContextFree(ctx);
      if (readErrno != 0) {
        RaisePtyErrnoError(api, msg.c_str(), readErrno);
      } else {
        RaiseErr(api, "OSError", msg.c_str());
      }
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr && ctx->resultStrLen > 0) {
      // The byte stream includes any carry-over a prior pty.read held back.
      result = PtyMakeReadBytes(api, LangReceiverPtr(api), ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    PtyAsyncContextFree(ctx);
    return result;
  }
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    RaiseErr(api, "OSError", "pty.readBytes: PTY is not open");
    return api->MakeBytes(api, "", 0);
  }
  // Consume output drained by a prior wait() first (same queue pty.read
  // serves): a bytes-form buffer carries NULs verbatim, a string form is
  // NUL-free text. Clearing before the return mirrors pty.read.
  LangSlot drainedB = api->Get(api, LangSlotObject(obj),
                               api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")), LANG_READ_HAND_OUT);
  if (drainedB.type == LANG_SLOT_BYTES && drainedB.value.ptrVal != nullptr) {
    auto *payload = static_cast<LangBytesBuffer *>(drainedB.value.ptrVal);
    LangSlot out = PtyMakeReadBytes(api, obj, payload->data, static_cast<size_t>(payload->len));
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
             api->MakeString(api, "", 0), LANG_SET_PUT);
    return out;
  }
  if (drainedB.type == LANG_SLOT_STRING && drainedB.value.strVal != nullptr && drainedB.value.strVal[0] != '\0') {
    LangSlot out = PtyMakeReadBytes(api, obj, drainedB.value.strVal, strlen(drainedB.value.strVal));
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
             api->MakeString(api, "", 0), LANG_SET_PUT);
    return out;
  }
  int timeoutMs = 1000;
  if (argc >= 1) {
    if (args[0].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "pty.readBytes: timeout must be an int");
      return api->MakeBytes(api, "", 0);
    }
    // Same range contract as pty.read: no truncating cast (2^32 would read
    // as an instant poll, 2^31 as an infinite wait).
    if (args[0].value.intVal > 2147483647LL) {
      RaiseErr(api, "ValueError", "pty.readBytes: timeout out of range (max 2147483647)");
      return api->MakeBytes(api, "", 0);
    }
    timeoutMs = static_cast<int>(args[0].value.intVal);
    if (timeoutMs < 0) {
      timeoutMs = -1;
    }
  }
  // Coroutine context: dispatch the blocking poll+read to the worker pool so
  // the event loop is not starved (parity with pty.read).
  if (api->coro->Frame(api) != nullptr) {
    CoroCompletionHub::Instance().Initialize(api);
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
    if (ctx == nullptr) {
      RaiseErr(api, "OSError", "pty.readBytes: allocation failed");
      return api->MakeBytes(api, "", 0);
    }
    ctx->langCoro = api->coro->Frame(api);
    ctx->langApi = api;
    ctx->masterFd = masterFd;
    ctx->timeoutMs = timeoutMs;
    // Register the in-flight read on the object so the close/kill/terminate
    // paths can flag it: a pool poll parked past close() holds the master's
    // open-file description and delays the tty hangup (see
    // PtyCancelInFlightRead). Single slot, symmetric to the write side.
    PtyBindInFlightCtx(api, LangSlotObject(obj), PtyReadCtxTag(), ctx);
    BlockingWorkQueue::Instance().Submit({
      .func =
        [](void *c) {
          auto *pc = static_cast<PtyAsyncContext *>(c);
          char buf[kPtyBufSize];
          struct pollfd pfd;
          pfd.fd = pc->masterFd;
          pfd.events = POLLIN;
          int ret = PtyPollRead(&pfd, pc);
          if (ret < 0) {
            pc->readErrno = errno;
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
              pc->readErrno = errno;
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
              LangWakeOpts wakeOpts{};
              wakeOpts.structSize = sizeof(LangWakeOpts);
              wakeOpts.frame = pc->langCoro;
              wakeOpts.ioContext = pc;
              int delivered = LANG_WAKE_REJECTED;
              api2->coro->Wake(api2, &wakeOpts, &delivered);
            },
            c);
        },
    });
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = PtyCoroContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
    return api->MakeBytes(api, "", 0);
  }
  char buf[kPtyBufSize];
  struct pollfd pfd;
  pfd.fd = masterFd;
  pfd.events = POLLIN;
  int ret = PtyPollTimed(api, &pfd, timeoutMs, nullptr);
  if (ret < 0) {
    RaisePtyErrnoError(api, "pty.readBytes: poll failed", errno);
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
      RaisePtyErrnoError(api, "pty.readBytes: read failed", errno);
      return api->MakeBytes(api, "", 0);
    }
    if (n > 0) {
      return PtyMakeReadBytes(api, obj, buf, static_cast<size_t>(n));
    }
  }
  return api->MakeBytes(api, "", 0);
}
// ========== PtyFileno (new: return master fd) ==========
LangSlot PtyFileno(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int masterFd = GetMasterFd(api, obj);
  if (masterFd < 0) {
    RaiseErr(api, "OSError", "pty.fileno: PTY is not open");
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, static_cast<long>(masterFd));
}
