#include "posix_compat.h"
#include "os_adapter.h"
#include "os_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"
#include "process_options.h"
#include "json_escape.h"

#ifdef _WIN32
using lang::common::U8ToWide;
#endif
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <sys/stat.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <mutex>
#include <algorithm>
#include <map>
#include <memory>
#include <atomic>
#include <chrono>
#include <thread>
#include <filesystem>
#include <random>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <set>
#include <tlhelp32.h>
#include <io.h>
#define getcwd _getcwd
#define chdir _chdir
#else
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/time.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#endif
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
static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
static std::string OsProcJsonArray(const std::vector<std::string> &items);
static std::string OsProcJsonEscape(const std::string &s);
static void OsProcEmit(LangModuleApi *api, const char *type, const std::string &details);
#if defined(_WIN32)
// The ungoverned shell-job park helper is defined late (next to the other
// Windows shell-job helpers); the early shell-child teardown path parks a
// job whose background members outlive the command.
static void OsWinParkShellJob(HANDLE job);
#endif
#ifndef _WIN32
static std::vector<std::string> OsProcBuildEnvStrings(const ProcessLaunchOptions &opts, LangModuleApi *api);
#endif
static void OsShellEmitSpawn(LangModuleApi *api, const std::string &cmd, const char *source, long pid) {
  const char *shell =
#ifdef _WIN32
    "cmd.exe";
#else
    "/bin/sh";
#endif
  std::string details = "{\"pid\":" + std::to_string(pid) + ",\"exe\":\"" + OsProcJsonEscape(shell) +
                        "\",\"argv\":" + OsProcJsonArray({shell, "-c", cmd}) + ",\"source\":\"" + std::string(source) +
                        "\"}";
  OsProcEmit(api, "process_spawn", details);
}
static void OsShellEmitExit(LangModuleApi *api, long code, const char *source) {
  OsProcEmit(api, "process_exit",
             "{\"exitCode\":" + std::to_string(code) + ",\"source\":\"" + std::string(source) + "\"}");
}
// Exit code of a shell command from the status pclose reports: the low byte
// for a normal exit, 128 + the signal number for a signal death, -1 when the
// status itself could not be collected.
static long OsShellExitCode(int status) {
#ifdef _WIN32
  return static_cast<long>(status);
#else
  if (status == -1) {
    return -1;
  }
  if (WIFEXITED(status)) {
    return WEXITSTATUS(status);
  }
  if (WIFSIGNALED(status)) {
    return 128 + WTERMSIG(status);
  }
  return -1;
#endif
}
// NUL-terminated literal or buffer to a length-carried string slot. Lives
// outside the platform branch so the Windows branch sees it too.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, std::strlen(s)); }
// Park release callback (LangParkOpts::cleanup). VM shutdown invokes this
// for HeapFrames abandoned in CORO_WAITING state, freeing the OsAsyncContext
// that would otherwise leak at process exit. The console guard of an
// abandoned shell command goes with it; the command record stays with the
// background thread that is still waiting on the command.
static void OsConsoleGuardRelease(void *guard);
void OsCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  OsAsyncContext *ctx = static_cast<OsAsyncContext *>(info->ctx);
  if (ctx != nullptr && ctx->consoleGuard != nullptr) {
    OsConsoleGuardRelease(ctx->consoleGuard);
    ctx->consoleGuard = nullptr;
  }
  OsAsyncContextFree(ctx);
}
using OsParkReleaseFn = void (*)(LangModuleApi *api, const LangParkInfo *info);
// Park (cleanup-only release): yields the coroutine; the native
// function returns right after and re-enters through its resume branch on
// wake. A nested-native park refusal raises the pending RuntimeError at the
// call boundary - returning here lets that happen with no further VM calls.
static void OsParkAndYield(LangModuleApi *api, void *ioContext, OsParkReleaseFn cleanup) {
  LangParkOpts opts{};
  opts.structSize = sizeof(LangParkOpts);
  opts.ioContext = ioContext;
  opts.cleanup = cleanup;
  int resumed = LANG_RESUMED;
  if (api->coro->Park(api, &opts, &resumed) != LANG_OK) {
    return;
  }
}
// Wake (frame form); the delivered verdict is fire-and-forget here.
static void OsWake(LangModuleApi *api, void *frame, void *ioContext) {
  LangWakeOpts opts{};
  opts.structSize = sizeof(LangWakeOpts);
  opts.frame = frame;
  opts.ioContext = ioContext;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &opts, &delivered);
}
#ifdef _WIN32
// Console input mode is shared kernel state across every process attached to
// the console: any child we spawn (_popen / system -> cmd.exe, powershell.exe,
// ...) rewrites it during its own startup, which silently breaks the parent's
// raw-mode input for the rest of the session - the parent's "raw mode on"
// bookkeeping cannot see external writers. Save the mode before spawning and
// restore it once the child exits so every spawn self-heals. The mutex is held
// for the guard's whole lifetime: two overlapping children would otherwise
// each save an already-clobbered mode and resurrect it on exit.
static std::mutex g_spawnConsoleMutex;
// Names whose in-process environment value is empty (Windows only): the
// CRT erases a variable set to an empty string, so the registry is the
// only place the "empty value is a valid value" contract can live.
static std::mutex g_emptyEnvMutex;
static std::set<std::string> g_emptyEnvNames;
class ConsoleModeGuard {
 public:
  ConsoleModeGuard() {
    {
      // The first live child saves the console's mode; the last one to end
      // restores it. The lock is taken for the bookkeeping only, never held
      // across the child's lifetime: the guard is created by the thread that
      // starts the child and destroyed by the thread that collects it.
      std::lock_guard<std::mutex> lock(g_spawnConsoleMutex);
      if (activeGuards_++ == 0) {
        HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode = 0;
        if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) {
          // Piped/redirected stdin: the real console (if any) is reachable via
          // CONIN$. Detached processes / services have no console - skip.
          h = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, 0, nullptr);
          openedHandle_ = h != INVALID_HANDLE_VALUE;
        }
        if (h != INVALID_HANDLE_VALUE) {
          savedHandle_ = h;
        }
        if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
          savedMode_ = mode;
          armed_ = true;
        }
      }
    }
    // Set console output code page to UTF-8 so popen captures UTF-8 output
    // from child processes (cmd.exe /c echo with non-ASCII chars).
    savedOutputCp_ = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
  }
  ~ConsoleModeGuard() {
    {
      std::lock_guard<std::mutex> lock(g_spawnConsoleMutex);
      if (--activeGuards_ == 0) {
        if (armed_) {
          SetConsoleMode(savedHandle_, savedMode_);
        }
        if (openedHandle_) {
          CloseHandle(savedHandle_);
        }
        armed_ = false;
        openedHandle_ = false;
      }
    }
    if (savedOutputCp_ != 0) {
      SetConsoleOutputCP(savedOutputCp_);
    }
  }
  ConsoleModeGuard(const ConsoleModeGuard &) = delete;
  ConsoleModeGuard &operator=(const ConsoleModeGuard &) = delete;

 private:
  static int activeGuards_;
  static HANDLE savedHandle_;
  static DWORD savedMode_;
  static bool armed_;
  static bool openedHandle_;
  UINT savedOutputCp_ = 0;
};
int ConsoleModeGuard::activeGuards_ = 0;
HANDLE ConsoleModeGuard::savedHandle_ = INVALID_HANDLE_VALUE;
DWORD ConsoleModeGuard::savedMode_ = 0;
bool ConsoleModeGuard::armed_ = false;
bool ConsoleModeGuard::openedHandle_ = false;
// Heap form for a shell command that outlives the native call (the
// coroutine form): created by the thread that starts the command, released
// by the thread that collects it.
static void *OsConsoleGuardAcquire() { return new ConsoleModeGuard(); }
static void OsConsoleGuardRelease(void *guard) { delete static_cast<ConsoleModeGuard *>(guard); }
#else
static void *OsConsoleGuardAcquire() { return nullptr; }
static void OsConsoleGuardRelease(void *guard) { (void)guard; }
#endif
// Validate popen mode: only "r"/"w". Pipes are byte channels and
// POSIX popen(3) itself rejects any other mode string (CPython's os.popen
// does the same on every platform); a "b" modifier is a guiding error --
// popen/popenBytes already deliver raw bytes.
static bool IsValidPopenMode(const char *mode) {
  if (mode == nullptr) {
    return false;
  }
  return strcmp(mode, "r") == 0 || strcmp(mode, "w") == 0;
}
// ---------- managed shell commands ----------
// A shell command (os.system / os.popen / os.popenBytes) is a managed child
// like the children of the other process creators: it is registered with
// the run so a hard termination reclaims it, and a governed run hands it
// only the host variables the run may read. In a governed run the command
// leads its own process group or job object and the whole command tree ends
// with the command; an ungoverned run keeps the command in the caller's
// process group, where an interactive command keeps the terminal's
// foreground status.
struct OsShellChild {
  long pid{0};
  bool governed{false};
  char mode{'n'};
#ifdef _WIN32
  HANDLE process{nullptr};
  HANDLE job{nullptr};
  FILE *stream{nullptr};
#else
  pid_t pidNative{0};
  int streamFd{-1};
#endif
};
// Frees a finished shell command record (the resume path of the coroutine
// form); the platform wait has already closed every handle it owns.
static void OsShellChildFree(void *child) { delete static_cast<OsShellChild *>(child); }
#ifndef _WIN32
// Starts `cmd` through /bin/sh -c. mode 'n' leaves the standard descriptors
// alone (os.system), 'r' feeds the command's stdout into a pipe the parent
// reads, 'w' feeds a pipe the parent writes into the command's stdin.
// Returns false with errno in *err when the command could not start.
static bool OsShellSpawn(const char *cmd, char mode, LangModuleApi *api, OsShellChild *child, int *err) {
  const LangPolicyApi *vmApi = api->policy;
  const bool governed = vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0;
  ProcessLaunchOptions opts;
  std::vector<std::string> envStrings = OsProcBuildEnvStrings(opts, api);
  std::vector<char *> envp;
  envp.reserve(envStrings.size() + 1);
  for (std::string &entry : envStrings) {
    envp.push_back(const_cast<char *>(entry.c_str()));
  }
  envp.push_back(nullptr);
  std::vector<char *> shellArgv = {const_cast<char *>("/bin/sh"), const_cast<char *>("-c"), const_cast<char *>(cmd),
                                   nullptr};
  int fds[2] = {-1, -1};
  if (mode != 'n' && pipe(fds) != 0) {
    *err = errno;
    return false;
  }
  if (fds[0] >= 0) {
    // dup2 in the child clears the flag on the duplicated descriptor, so the
    // wiring survives exec while no later child inherits the parent's ends.
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
  }
  const rlim_t childFsLimit = ChildFsSizeLimit(api);
  const pid_t pid = fork();
  if (pid < 0) {
    *err = errno;
    if (fds[0] >= 0) {
      close(fds[0]);
      close(fds[1]);
    }
    return false;
  }
  if (pid == 0) {
    if (governed) {
      setpgid(0, 0);
    }
    if (mode == 'r') {
      dup2(fds[1], 1);
    } else if (mode == 'w') {
      dup2(fds[0], 0);
    }
    if (fds[0] >= 0) {
      close(fds[0]);
      close(fds[1]);
    }
    if (!ApplyChildFsSizeLimit(childFsLimit)) {
      _exit(126);
    }
    execve("/bin/sh", shellArgv.data(), envp.data());
    _exit(127);
  }
  if (governed) {
    setpgid(pid, pid);
  }
  child->pidNative = pid;
  child->pid = static_cast<long>(pid);
  child->governed = governed;
  child->mode = mode;
  if (mode == 'r') {
    close(fds[1]);
    child->streamFd = fds[0];
  } else if (mode == 'w') {
    close(fds[0]);
    child->streamFd = fds[1];
  }
  if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
    vmApi->RegisterManagedProcess(api, child->pid, governed ? child->pid : 0);
  }
  return true;
}

// Drains `streamFd` (the 'r' mode pipe) to end-of-file into `output`.
static void OsShellDrain(int streamFd, std::string *output) {
  char buf[4096];
  for (;;) {
    const ssize_t n = read(streamFd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (n == 0) {
      break;
    }
    output->append(buf, static_cast<size_t>(n));
  }
}

// Collects the 'r' mode output of a started command before the wait.
static void OsShellDrainOutput(OsShellChild *child, std::string *output) {
  if (child->mode == 'r' && child->streamFd >= 0) {
    OsShellDrain(child->streamFd, output);
  }
}

// Waits for the command, ends what is left of a governed command's tree and
// releases the registration. Returns the wait status, or -1 when the status
// cannot be collected.
static int OsShellWait(OsShellChild *child, LangModuleApi *api) {
  if (child->streamFd >= 0) {
    close(child->streamFd);
    child->streamFd = -1;
  }
  if (child->governed && child->pidNative > 0) {
    // WNOWAIT reports the shell's exit without reaping it, so its pid stays
    // allocated and the group kill cannot reach an unrelated process that
    // received the same number.
    siginfo_t info;
    memset(&info, 0, sizeof(info));
    for (;;) {
      if (waitid(P_PID, child->pidNative, &info, WEXITED | WNOWAIT) == 0) {
        break;
      }
      if (errno != EINTR) {
        break;
      }
    }
    kill(static_cast<pid_t>(-child->pidNative), SIGKILL);
  }
  int status = 0;
  for (;;) {
    const pid_t r = waitpid(child->pidNative, &status, 0);
    if (r == static_cast<pid_t>(child->pidNative)) {
      break;
    }
    if (r < 0 && errno == EINTR) {
      continue;
    }
    status = -1;
    break;
  }
  const LangPolicyApi *vmApi = api != nullptr ? api->policy : nullptr;
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, child->pid);
  }
  return status;
}
#else
static std::string OsWinProcWideToUtf8(const std::wstring &w);
static HANDLE OsWinCreateKillOnCloseJob(HANDLE process);
static void OsWinParkShellJob(HANDLE job);

// Builds the child's environment block from the inherited variables (the
// governed-run verdict decides each one), the explicit map and the
// inherited policy channel. *rebuilt tells whether the block differs from
// the parent environment; an unchanged child may inherit it directly.
static std::vector<wchar_t> OsWinBuildChildEnv(const ProcessLaunchOptions &opts, LangModuleApi *api, bool *rebuilt) {
  const std::function<bool(const std::string &)> inheritFilter = MakeEnvInheritFilter(api);
  std::vector<std::wstring> envEntries;
  bool filtered = false;
  if (!opts.clearEnv) {
    LPWCH block = GetEnvironmentStringsW();
    if (block != nullptr) {
      for (const wchar_t *p = block; *p != L'\0'; p += wcslen(p) + 1) {
        std::wstring entry(p);
        if (!entry.empty() && entry[0] == L'=') {
          continue;
        }
        size_t eq = entry.find(L'=');
        std::string name = OsWinProcWideToUtf8(eq == std::wstring::npos ? entry : entry.substr(0, eq));
        bool overridden = false;
        for (const auto &kv : opts.env) {
          if (kv.first == name) {
            overridden = true;
            break;
          }
        }
        if (!overridden && (IsPlatformRequiredEnv(name) || !inheritFilter || inheritFilter(name))) {
          envEntries.push_back(entry);
        } else if (!overridden) {
          filtered = true;
        }
      }
      FreeEnvironmentStringsW(block);
    }
  }
  for (const auto &kv : opts.env) {
    envEntries.push_back(U8ToWide((kv.first + "=" + kv.second).c_str()));
  }
  if (opts.clearEnv) {
    KeepPlatformRequiredEnv(envEntries);
  }
  // The inherited policy channel survives an explicit environment block.
  {
    const char *inherited = std::getenv(kInheritedPolicyEnvName);
    if (inherited != nullptr && inherited[0] != '\0') {
      const std::wstring prefix = U8ToWide((std::string(kInheritedPolicyEnvName) + "=").c_str());
      const std::wstring entry = U8ToWide((std::string(kInheritedPolicyEnvName) + "=" + inherited).c_str());
      bool present = false;
      for (std::wstring &envEntry : envEntries) {
        if (envEntry.compare(0, prefix.size(), prefix) == 0) {
          envEntry = entry;
          present = true;
        }
      }
      if (!present) {
        envEntries.push_back(entry);
      }
    }
  }
  *rebuilt = opts.clearEnv || !opts.env.empty() || filtered;
  std::vector<wchar_t> envBlock;
  std::sort(envEntries.begin(), envEntries.end());
  for (const auto &entry : envEntries) {
    envBlock.insert(envBlock.end(), entry.begin(), entry.end());
    envBlock.push_back(L'\0');
  }
  if (envBlock.empty()) {
    envBlock.push_back(L'\0');
  }
  envBlock.push_back(L'\0');
  return envBlock;
}

// cmd /s /c "<command>": with /s the shell strips exactly the first and the
// last quote of the text that follows /c, so the command arrives verbatim
// whatever quotes it contains itself.
static std::wstring OsWinShellCommandLine(const std::string &cmd) {
  wchar_t comspec[MAX_PATH + 1];
  const DWORD n = GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH + 1);
  const std::wstring shell = (n > 0 && n <= MAX_PATH) ? std::wstring(comspec, n) : L"cmd.exe";
  return L"\"" + shell + L"\" /s /c \"" + U8ToWide(cmd.c_str()) + L"\"";
}

// Starts `cmd` through cmd.exe on the Windows spawn path of os.system /
// os.popen / os.popenBytes. mode 'n' keeps the standard descriptors, 'r'
// feeds the command's stdout into a pipe the parent reads, 'w' feeds a pipe
// the parent writes into the command's stdin. The command tree runs in a
// kill-on-close job object. Returns false with the Win32 error in *err.
static bool OsShellSpawn(const std::string &cmd, char mode, LangModuleApi *api, OsShellChild *child, int *err) {
  SECURITY_ATTRIBUTES inheritable{};
  inheritable.nLength = sizeof(inheritable);
  inheritable.bInheritHandle = TRUE;
  HANDLE pipeRead = nullptr;
  HANDLE pipeWrite = nullptr;
  if (mode != 'n' && !CreatePipe(&pipeRead, &pipeWrite, &inheritable, 0)) {
    *err = static_cast<int>(GetLastError());
    return false;
  }
  // The parent's pipe end stays private; the command inherits the other end.
  HANDLE parentEnd = mode == 'r' ? pipeRead : (mode == 'w' ? pipeWrite : nullptr);
  HANDLE childEnd = mode == 'r' ? pipeWrite : (mode == 'w' ? pipeRead : nullptr);
  if (parentEnd != nullptr) {
    SetHandleInformation(parentEnd, HANDLE_FLAG_INHERIT, 0);
  }
  // The kept standard handles need inheritable copies for the command.
  HANDLE keptStdIn = nullptr;
  HANDLE keptStdOut = nullptr;
  HANDLE keptStdErr = nullptr;
  auto duplicateInheritable = [](HANDLE source, HANDLE *target) {
    if (source == nullptr || source == INVALID_HANDLE_VALUE) {
      return;
    }
    HANDLE copy = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
      *target = copy;
    }
  };
  duplicateInheritable(GetStdHandle(STD_INPUT_HANDLE), &keptStdIn);
  duplicateInheritable(GetStdHandle(STD_OUTPUT_HANDLE), &keptStdOut);
  duplicateInheritable(GetStdHandle(STD_ERROR_HANDLE), &keptStdErr);
  auto closeSetup = [&]() {
    if (childEnd != nullptr) {
      CloseHandle(childEnd);
    }
    if (keptStdIn != nullptr) {
      CloseHandle(keptStdIn);
    }
    if (keptStdOut != nullptr) {
      CloseHandle(keptStdOut);
    }
    if (keptStdErr != nullptr) {
      CloseHandle(keptStdErr);
    }
  };
  ProcessLaunchOptions opts;
  bool envRebuilt = false;
  std::vector<wchar_t> envBlock = OsWinBuildChildEnv(opts, api, &envRebuilt);
  std::wstring commandLine = OsWinShellCommandLine(cmd);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = mode == 'w' ? childEnd : keptStdIn;
  si.hStdOutput = mode == 'r' ? childEnd : keptStdOut;
  si.hStdError = keptStdErr;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE,
                      CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, envRebuilt ? envBlock.data() : nullptr, nullptr,
                      &si, &pi)) {
    *err = static_cast<int>(GetLastError());
    if (parentEnd != nullptr) {
      CloseHandle(parentEnd);
    }
    closeSetup();
    return false;
  }
  HANDLE job = OsWinCreateKillOnCloseJob(pi.hProcess);
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  child->pid = static_cast<long>(pi.dwProcessId);
  child->process = pi.hProcess;
  child->job = job;
  child->mode = mode;
  const LangPolicyApi *vmApi = api->policy;
  child->governed = vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0;
  closeSetup();
  if (parentEnd != nullptr) {
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(parentEnd), 0);
    if (fd < 0) {
      CloseHandle(parentEnd);
    } else {
      child->stream = _fdopen(fd, mode == 'r' ? "r" : "w");
      if (child->stream == nullptr) {
        _close(fd);
      }
    }
  }
  if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
    vmApi->RegisterManagedProcess(api, child->pid, 0);
  }
  return true;
}

// Collects the 'r' mode output of a started command before the wait.
static void OsShellDrainOutput(OsShellChild *child, std::string *output) {
  if (child->mode != 'r' || child->stream == nullptr) {
    return;
  }
  char buf[4096];
  size_t nread;
  while ((nread = std::fread(buf, 1, sizeof(buf), child->stream)) > 0) {
    output->append(buf, nread);
  }
}

// cmd.exe writes ANSI-encoded bytes when a command ignores the UTF-8
// console code page; output that is not valid UTF-8 is read as the system
// ANSI code page instead.
static void OsWinOutputToUtf8(std::string *output) {
  if (lang::common::IsValidUtf8(output->data(), output->size())) {
    return;
  }
  const int wlen = MultiByteToWideChar(CP_ACP, 0, output->data(), static_cast<int>(output->size()), nullptr, 0);
  if (wlen <= 0) {
    return;
  }
  std::wstring wbuf(static_cast<size_t>(wlen), L'\0');
  MultiByteToWideChar(CP_ACP, 0, output->data(), static_cast<int>(output->size()), wbuf.data(), wlen);
  const int ulen = WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), wlen, nullptr, 0, nullptr, nullptr);
  if (ulen <= 0) {
    return;
  }
  std::string utf8(static_cast<size_t>(ulen), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), wlen, utf8.data(), ulen, nullptr, nullptr);
  *output = utf8;
}

// Waits for the command, closes its pipe, releases the registration and
// returns the command's exit code. A governed run ends the whole command
// tree with the command; an ungoverned run lets processes the command
// started in the background (cmd's start) live on under the job until the
// interpreter exits, where the job's kill-on-close rule reclaims them with
// the run.
static int OsShellWait(OsShellChild *child, LangModuleApi *api) {
  if (child->stream != nullptr) {
    std::fclose(child->stream);
    child->stream = nullptr;
  }
  WaitForSingleObject(child->process, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(child->process, &code);
  CloseHandle(child->process);
  child->process = nullptr;
  const LangPolicyApi *vmApi = api != nullptr ? api->policy : nullptr;
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, child->pid);
  }
  if (child->job != nullptr) {
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
    DWORD returned = 0;
    const bool membersLeft = !child->governed &&
                             QueryInformationJobObject(child->job, JobObjectBasicAccountingInformation, &accounting,
                                                       sizeof(accounting), &returned) &&
                             accounting.ActiveProcesses > 0;
    if (membersLeft) {
      OsWinParkShellJob(child->job);
    } else {
      CloseHandle(child->job);
    }
    child->job = nullptr;
  }
  return static_cast<int>(code);
}
#endif
LangSlot OsGetenv(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "getEnv requires (name: str[, default: any])");
    return api->MakeVoid(api);
  }
#ifdef _WIN32
  // Win32/CRT treat an empty set as deletion, so the CRT answer cannot
  // distinguish "empty value" from "absent". Names whose in-process value
  // is empty answer from the registry first; child processes still observe
  // the deletion (the Win32 block is unavoidable).
  {
    std::lock_guard<std::mutex> emptyLock(g_emptyEnvMutex);
    if (g_emptyEnvNames.count(args[0].value.strVal) != 0) {
      return MkStr(api, "");
    }
  }
#endif
  const char *val = getenv(args[0].value.strVal);
  if (val == nullptr) {
    // return caller-provided default (void when omitted)
    if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
      return args[1];
    }
    return api->MakeVoid(api);
  }
  return MkStr(api, val);
}
// Report a typed os error carrying .errno (and optionally .path)
// extension attributes; the caller returns right after the call and the
// boundary raises the typed error.
static void RaiseOsErrnoError(LangModuleApi *api, const char *typeName, const char *msg, int err) {
  LangSlot errnoVal = api->MakeInt(api, err);
  const char *names[] = {"errno"};
  LangSlot vals[] = {errnoVal};
  RaiseErrEx(api, typeName, msg, names, vals, 1);
}
// True when a VM-staged string argument carries an embedded NUL byte. os
// consumes commands, argv elements, environment values and paths as C
// strings, so such an argument would silently truncate onto its prefix
// (a command losing its tail mid-token, a path landing on the wrong target).
static bool OsArgHasNul(const LangSlot &arg) {
  if (arg.type != LANG_SLOT_STRING || arg.value.strVal == nullptr) {
    return false;
  }
  size_t len = arg.strLen != 0 ? arg.strLen : strlen(arg.value.strVal);
  return memchr(arg.value.strVal, '\0', len) != nullptr;
}
static void OsRejectNul(LangModuleApi *api, const char *what) {
  std::string msg = std::string(what) + " must not contain NUL bytes";
  RaiseErr(api, "ValueError", msg.c_str());
}
// The inherited policy channel is read-only for the running script: a run
// that received a policy baseline cannot rewrite or drop what its own
// children will receive. Ordinary runs carry no channel and are unaffected.
static bool OsRejectPolicyChannelWrite(LangModuleApi *api, const LangSlot &nameSlot) {
  if (std::getenv(kInheritedPolicyEnvName) == nullptr || nameSlot.type != LANG_SLOT_STRING ||
      nameSlot.value.strVal == nullptr || strcmp(nameSlot.value.strVal, kInheritedPolicyEnvName) != 0) {
    return false;
  }
  RaiseErr(api, "PermissionError", "the inherited policy options are read-only for this run");
  return true;
}
// Expand a leading ~ or ~user prefix to the matching home directory (HOME /
// USERPROFILE, or the passwd database for ~user). The path gate judges the
// expanded form, so the os module must hand the syscall the same string:
// without this, a home-granted chDir("~/dir") is judged on the home target
// while chdir() touches a literal "~" directory under the cwd (and a home
// deny rule refuses an operation that never reads the home).
static std::string OsExpandTilde(const std::string &path) {
  std::string result = path;
  if (result.empty() || result[0] != '~') {
    return result;
  }
  size_t slashPos = result.find('/');
#ifdef _WIN32
  size_t altSlash = result.find('\\');
  if (slashPos == std::string::npos || (altSlash != std::string::npos && altSlash < slashPos)) {
    slashPos = altSlash;
  }
#endif
  std::string tildePart = (slashPos == std::string::npos) ? result.substr(1) : result.substr(1, slashPos - 1);
  std::string homeDir;
  if (tildePart.empty()) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (home == nullptr) {
      home = getenv("USERPROFILE");
    }
#endif
    if (home != nullptr) {
      homeDir = home;
    }
  } else {
#ifndef _WIN32
    struct passwd pw;
    struct passwd *pwResult = nullptr;
    char buf[16384];
    if (getpwnam_r(tildePart.c_str(), &pw, buf, sizeof(buf), &pwResult) == 0 && pwResult != nullptr) {
      homeDir = pw.pw_dir;
    }
#endif
  }
  if (!homeDir.empty()) {
    result = (slashPos == std::string::npos) ? homeDir : homeDir + result.substr(slashPos);
  }
  return result;
}
LangSlot OsSetenv(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "setEnv requires (name: str, value: str)");
    return api->MakeVoid(api);
  }
  if (OsArgHasNul(args[0]) || OsArgHasNul(args[1])) {
    OsRejectNul(api, "setEnv: name/value");
    return api->MakeVoid(api);
  }
  if (args[0].value.strVal[0] == '\0') {
    // empty name -> ValueError.
    RaiseErr(api, "ValueError", "setEnv: variable name must not be empty");
    return api->MakeVoid(api);
  }
  if (OsRejectPolicyChannelWrite(api, args[0])) {
    return api->MakeVoid(api);
  }
#ifdef _WIN32
  bool ok = _putenv_s(args[0].value.strVal, args[1].value.strVal) == 0;
  if (ok) {
    // Track the empty-value contract (see OsGetenv's registry note): an
    // empty set erases the CRT entry and registers the name; a non-empty
    // set or an unset drops the registration.
    std::lock_guard<std::mutex> emptyLock(g_emptyEnvMutex);
    if (args[1].value.strVal[0] == '\0') {
      g_emptyEnvNames.insert(args[0].value.strVal);
    } else {
      g_emptyEnvNames.erase(args[0].value.strVal);
    }
  }
#else
  bool ok = setenv(args[0].value.strVal, args[1].value.strVal, 1) == 0;
#endif
  if (!ok) {
    RaiseOsErrnoError(api, "OSError", "setEnv: failed to set environment variable", errno);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot OsUnsetenv(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "unsetEnv requires a string name");
    return api->MakeVoid(api);
  }
  if (OsArgHasNul(args[0])) {
    OsRejectNul(api, "unsetEnv: name");
    return api->MakeVoid(api);
  }
  if (args[0].value.strVal[0] == '\0') {
    // empty name -> ValueError.
    RaiseErr(api, "ValueError", "unsetEnv: variable name must not be empty");
    return api->MakeVoid(api);
  }
  if (OsRejectPolicyChannelWrite(api, args[0])) {
    return api->MakeVoid(api);
  }
#ifdef _WIN32
  bool ok = _putenv_s(args[0].value.strVal, "") == 0;
  if (ok) {
    std::lock_guard<std::mutex> emptyLock(g_emptyEnvMutex);
    g_emptyEnvNames.erase(args[0].value.strVal);
  }
#else
  bool ok = unsetenv(args[0].value.strVal) == 0;
#endif
  if (!ok) {
    RaiseOsErrnoError(api, "OSError", "unsetEnv: failed to remove environment variable", errno);
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// Starts a shell command and records its spawn event, or raises the typed
// error `typeName` with `message` when the command cannot start.
static bool OsShellStart(LangModuleApi *api, const std::string &cmd, char mode, const char *source,
                         const char *typeName, const std::string &message, OsShellChild *child) {
  int err = 0;
  if (!OsShellSpawn(cmd.c_str(), mode, api, child, &err)) {
    RaiseOsErrnoError(api, typeName, message.c_str(), err);
    return false;
  }
  OsShellEmitSpawn(api, cmd, source, child->pid);
  return true;
}

// The exit code os.system reports for a finished command: the shell's exit
// status, 128 + the signal number for a signal death, -1 when the status
// itself could not be collected.
static long OsShellSystemExitCode(int status) {
#ifdef _WIN32
  // cmd.exe reports arbitrary values (9009 for a command it cannot find);
  // the low byte keeps the 0-255 range of the other platforms.
  return static_cast<long>(status) & 0xFF;
#else
  if (status == -1) {
    return -1;
  }
  if (WIFEXITED(status)) {
    return WEXITSTATUS(status);
  }
  if (WIFSIGNALED(status)) {
    return 128 + WTERMSIG(status);
  }
  return -1;
#endif
}

// Runs a shell command to completion for the synchronous form: starts it
// under the console guard, waits, and writes the exit code or the spawn
// failure into `ctx`. Returns false when the command could not start (the
// typed error is pending). The caller brackets the call with the native
// wait point.
static bool OsShellRunSync(LangModuleApi *api, const std::string &cmd, char mode, const char *source,
                           const char *typeName, const std::string &message, OsShellChild *child, int *status) {
#ifdef _WIN32
  ConsoleModeGuard consoleModeGuard;
#endif
  if (!OsShellStart(api, cmd, mode, source, typeName, message, child)) {
    return false;
  }
  *status = OsShellWait(child, api);
  return true;
}

// Starts a shell command for the coroutine form. The command starts on the
// calling thread so its registration and spawn event precede the yield; the
// background thread only waits for it. Returns false when the command could
// not start (the typed error is pending).
static bool OsShellStartAsync(LangModuleApi *api, const std::string &cmd, char mode, const char *source,
                              const char *typeName, const std::string &message, OsAsyncContext *ctx) {
  ctx->shellChild = new OsShellChild();
  ctx->consoleGuard = OsConsoleGuardAcquire();
  if (!OsShellStart(api, cmd, mode, source, typeName, message, static_cast<OsShellChild *>(ctx->shellChild))) {
    OsShellChildFree(ctx->shellChild);
    ctx->shellChild = nullptr;
    OsConsoleGuardRelease(ctx->consoleGuard);
    ctx->consoleGuard = nullptr;
    return false;
  }
  return true;
}

// Releases the command record and the console guard of a resumed coroutine
// shell command.
static void OsShellFinishAsync(OsAsyncContext *ctx) {
  OsShellChildFree(ctx->shellChild);
  ctx->shellChild = nullptr;
  OsConsoleGuardRelease(ctx->consoleGuard);
  ctx->consoleGuard = nullptr;
}

LangSlot OsSystem(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: extract result and return
  if (api->coro->ResumeContext(api) != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->coro->ResumeContext(api);
    int resultInt = static_cast<int>(ctx->resultInt);
    OsShellFinishAsync(ctx);
    if (ctx->errorMsg != nullptr) {
      // Copy the message out, free the context (and its malloc'd message),
      // then report; the boundary raises the typed error after this returns.
      std::string msg(ctx->errorMsg);
      OsAsyncContextFree(ctx);
      RaiseErr(api, "RuntimeError", msg.c_str());
      return api->MakeInt(api, resultInt);
    }
    LangSlot result = api->MakeInt(api, resultInt);
    OsAsyncContextFree(ctx);
    OsShellEmitExit(api, resultInt, "system");
    return result;
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "system requires a command string");
    return api->MakeInt(api, -1);
  }
  if (OsArgHasNul(args[0])) {
    OsRejectNul(api, "system: command");
    return api->MakeInt(api, -1);
  }
  const std::string cmd(args[0].value.strVal);
  // Not in coroutine context - synchronous fallback (finalizer or embedder
  // thread): the child wait blocks the calling thread for the command's full
  // lifetime. Hold a native wait point; the primitives no-op inside a running
  // collect (the finalizer case) and off executors, so this is a pure
  // defensive bracket for executor contexts.
  if (api->coro->Frame(api) == nullptr) {
    int status = 0;
    OsShellChild child;
    api->vm->BeginNativeWait(api);
    if (!OsShellRunSync(api, cmd, 'n', "system", "OSError", "system: failed to run command", &child, &status)) {
      api->vm->EndNativeWait(api);
      return api->MakeInt(api, -1);
    }
    api->vm->EndNativeWait(api);
    const long result = OsShellSystemExitCode(status);
    if (result < 0) {
      // The wait could not collect the status (ECHILD): surface it as an
      // OSError, never as a -1 return.
      RaiseOsErrnoError(api, "OSError", "system: failed to run command", ECHILD);
      return api->MakeInt(api, -1);
    }
    OsShellEmitExit(api, result, "system");
    return api->MakeInt(api, result);
  }
  // First call: create context, start the command, dispatch the wait to a
  // background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->cmd = strdup(cmd.c_str());
  ctx->resultInt = -1;
  if (!OsShellStartAsync(api, cmd, 'n', "system", "OSError", "system: failed to run command", ctx)) {
    OsAsyncContextFree(ctx);
    return api->MakeInt(api, -1);
  }
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        const int status =
          OsShellWait(static_cast<OsShellChild *>(oc->shellChild), static_cast<LangModuleApi *>(oc->langApi));
        oc->resultInt = static_cast<int>(OsShellSystemExitCode(status));
        if (oc->resultInt < 0) {
          // The status could not be collected: record a typed error so the
          // resume path surfaces OSError instead of returning -1.
          oc->errorMsg = strdup("system: failed to run command");
          oc->resultInt = ECHILD;
          oc->errorType = strdup("OSError");
        }
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            OsWake(api, oc->langCoro, oc);
          },
          c);
      },
  });
  OsParkAndYield(api, ctx, OsCoroContextCleanup);
  return api->MakeInt(api, -1);
}
LangSlot OsPopen(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: extract result string and return (strict UTF-8 validated)
  if (api->coro->ResumeContext(api) != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->coro->ResumeContext(api);
    // The command has run to completion once its output buffer exists; its
    // exit is recorded before any output-validation refusal is raised.
    if (ctx->resultStr != nullptr) {
      OsShellEmitExit(api, ctx->resultInt, "popen");
    }
    OsShellFinishAsync(ctx);
    if (ctx->errorMsg != nullptr) {
      // Typed resume error: ProcessError with .exitCode/.cmd, or
      // ValueError(.position) for invalid UTF-8 output.
      std::string msgCopy = ctx->errorMsg;
      bool isUtf8Error = msgCopy.find("invalid UTF-8") != std::string::npos;
      bool isNulError = msgCopy.find("NUL bytes") != std::string::npos;
      int exitCode = ctx->resultInt;
      std::string cmdCopy = ctx->cmd != nullptr ? ctx->cmd : "";
      OsAsyncContextFree(ctx);
      if (isUtf8Error || isNulError) {
        // Content-fidelity refusals are ValueErrors (invalid UTF-8 has no
        // byte position recorded - streamed read; carry .position = -1 to
        // satisfy the SPEC field shape).
        LangSlot posVal = api->MakeInt(api, -1);
        const char *names[] = {"position"};
        LangSlot vals[] = {posVal};
        RaiseErrEx(api, "ValueError", msgCopy.c_str(), names, vals, 1);
        return api->MakeString(api, "", 0);
      }
      LangSlot exitVal = api->MakeInt(api, exitCode);
      LangSlot cmdVal = api->MakeString(api, cmdCopy.data(), cmdCopy.size());
      const char *names[] = {"exitCode", "cmd"};
      LangSlot vals[] = {exitVal, cmdVal};
      RaiseErrEx(api, "ProcessError", msgCopy.c_str(), names, vals, 2);
      return api->MakeString(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      if (!lang::common::IsValidUtf8(ctx->resultStr, static_cast<size_t>(ctx->resultStrLen))) {
        OsAsyncContextFree(ctx);
        RaiseErr(api, "ValueError", "popen: command output contains invalid UTF-8 bytes");
        return api->MakeString(api, "", 0);
      }
      result = MkStr(api, ctx->resultStr);
    } else {
      result = api->MakeString(api, "", 0);
    }
    OsAsyncContextFree(ctx);
    return result;
  }
  // Contract: popen(cmd, mode="r") -- default mode.
  // Validate the command first, independently of the mode argument.
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "popen requires (command: str[, mode: str])");
    return api->MakeString(api, "", 0);
  }
  if (OsArgHasNul(args[0])) {
    OsRejectNul(api, "popen: command");
    return api->MakeString(api, "", 0);
  }
  const char *modeStr = "r";
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "popen requires (command: str[, mode: str])");
      return api->MakeString(api, "", 0);
    }
    modeStr = args[1].value.strVal;
  }
  if (!IsValidPopenMode(modeStr)) {
    RaiseErr(api, "ValueError",
             "popen: mode must be \"r\" or \"w\" (pipes are byte channels; use popenBytes for bytes)");
    return api->MakeString(api, "", 0);
  }
  const std::string cmd(args[0].value.strVal);
  const char mode = modeStr[0];
  // Not in coroutine context - synchronous fallback (finalizer or embedder
  // thread): popen+drain+pclose blocks the calling thread for the command's
  // full lifetime - native wait point across the syscall span, no module-API
  // calls inside (the error paths End first).
  if (api->coro->Frame(api) == nullptr) {
    int status = 0;
    std::string output;
    OsShellChild child;
    api->vm->BeginNativeWait(api);
    if (!OsShellRunSync(api, cmd, mode, "popen", "ProcessError", "popen: failed to spawn command", &child, &status)) {
      api->vm->EndNativeWait(api);
      return api->MakeString(api, "", 0);
    }
    OsShellDrainOutput(&child, &output);
#ifdef _WIN32
    OsWinOutputToUtf8(&output);
#endif
    const long exitCode = OsShellExitCode(status);
    api->vm->EndNativeWait(api);
    OsShellEmitExit(api, exitCode, "popen");
    if (output.find('\0') != std::string::npos) {
      RaiseErr(api, "ValueError", "popen: command output contains NUL bytes (use popenBytes)");
      return api->MakeString(api, "", 0);
    }
    if (!lang::common::IsValidUtf8(output.data(), output.size())) {
      RaiseErr(api, "ValueError", "popen: command output contains invalid UTF-8 bytes");
      return api->MakeString(api, "", 0);
    }
    return api->MakeString(api, output.data(), output.size());
  }
  // First call: create context, start the command, dispatch the drain and
  // wait to a background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->cmd = strdup(cmd.c_str());
  ctx->mode = strdup(modeStr);
  ctx->resultStr = nullptr;
  ctx->resultStrLen = 0;
  if (!OsShellStartAsync(api, cmd, mode, "popen", "ProcessError", "popen: failed to spawn command", ctx)) {
    OsAsyncContextFree(ctx);
    return api->MakeString(api, "", 0);
  }
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        std::string output;
        OsShellDrainOutput(static_cast<OsShellChild *>(oc->shellChild), &output);
        const int status =
          OsShellWait(static_cast<OsShellChild *>(oc->shellChild), static_cast<LangModuleApi *>(oc->langApi));
        oc->resultInt = OsShellExitCode(status);
        oc->resultStrLen = static_cast<int>(output.size());
        oc->resultStr = (char *)malloc(output.size() + 1);
        memcpy(oc->resultStr, output.c_str(), output.size());
        oc->resultStr[output.size()] = '\0';
        if (output.find('\0') != std::string::npos) {
          oc->errorMsg = strdup("popen: command output contains NUL bytes (use popenBytes)");
          oc->errorType = strdup("ValueError");
          oc->errnoVal = 0;
          return;
        }
        if (!lang::common::IsValidUtf8(output.data(), output.size())) {
          oc->errorMsg = strdup("popen: command output contains invalid UTF-8 bytes");
          oc->errorType = strdup("ValueError");
          oc->errnoVal = 0;
        }
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            OsWake(api, oc->langCoro, oc);
          },
          c);
      },
  });
  OsParkAndYield(api, ctx, OsCoroContextCleanup);
  return api->MakeString(api, "", 0);
}
LangSlot OsPopenBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: extract raw bytes and return (no decode)
  if (api->coro->ResumeContext(api) != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->coro->ResumeContext(api);
    if (ctx->resultStr != nullptr) {
      OsShellEmitExit(api, ctx->resultInt, "popenBytes");
    }
    OsShellFinishAsync(ctx);
    if (ctx->errorMsg != nullptr) {
      // Typed resume error: ProcessError with .exitCode/.cmd. Mirrors
      // OsPopen's resume path.
      std::string msgCopy = ctx->errorMsg;
      int exitCode = ctx->resultInt;
      std::string cmdCopy = ctx->cmd != nullptr ? ctx->cmd : "";
      OsAsyncContextFree(ctx);
      LangSlot exitVal = api->MakeInt(api, exitCode);
      LangSlot cmdVal = api->MakeString(api, cmdCopy.data(), cmdCopy.size());
      const char *names[] = {"exitCode", "cmd"};
      LangSlot vals[] = {exitVal, cmdVal};
      RaiseErrEx(api, "ProcessError", msgCopy.c_str(), names, vals, 2);
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      result = api->MakeBytes(api, ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    OsAsyncContextFree(ctx);
    return result;
  }
  // Contract: popenBytes(cmd, mode="r") -- default mode.
  // Validate the command first, independently of the mode argument.
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "popenBytes requires (command: str[, mode: str])");
    return api->MakeBytes(api, "", 0);
  }
  if (OsArgHasNul(args[0])) {
    OsRejectNul(api, "popenBytes: command");
    return api->MakeBytes(api, "", 0);
  }
  const char *modeStr = "r";
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (args[1].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "popenBytes requires (command: str[, mode: str])");
      return api->MakeBytes(api, "", 0);
    }
    modeStr = args[1].value.strVal;
  }
  if (!IsValidPopenMode(modeStr)) {
    RaiseErr(api, "ValueError", "popenBytes: mode must be \"r\" or \"w\" (already a byte channel, no \"b\" modifier)");
    return api->MakeBytes(api, "", 0);
  }
  const std::string cmd(args[0].value.strVal);
  const char mode = modeStr[0];
  // Not in coroutine context - synchronous fallback (native wait point
  // across the popen+drain+pclose span, no module-API calls inside; the
  // error path Ends first).
  if (api->coro->Frame(api) == nullptr) {
    int status = 0;
    std::string output;
    OsShellChild child;
    api->vm->BeginNativeWait(api);
    if (!OsShellRunSync(api, cmd, mode, "popenBytes", "ProcessError", "popenBytes: failed to spawn command", &child,
                        &status)) {
      api->vm->EndNativeWait(api);
      return api->MakeBytes(api, "", 0);
    }
    OsShellDrainOutput(&child, &output);
    const long exitCode = OsShellExitCode(status);
    api->vm->EndNativeWait(api);
    OsShellEmitExit(api, exitCode, "popenBytes");
    return api->MakeBytes(api, output.data(), output.size());
  }
  // First call: create context, start the command, dispatch the drain and
  // wait to a background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->cmd = strdup(cmd.c_str());
  ctx->mode = strdup(modeStr);
  ctx->resultStr = nullptr;
  ctx->resultStrLen = 0;
  if (!OsShellStartAsync(api, cmd, mode, "popenBytes", "ProcessError", "popenBytes: failed to spawn command", ctx)) {
    OsAsyncContextFree(ctx);
    return api->MakeString(api, "", 0);
  }
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        std::string output;
        OsShellDrainOutput(static_cast<OsShellChild *>(oc->shellChild), &output);
        const int status =
          OsShellWait(static_cast<OsShellChild *>(oc->shellChild), static_cast<LangModuleApi *>(oc->langApi));
        oc->resultInt = OsShellExitCode(status);
        oc->resultStrLen = static_cast<int>(output.size());
        oc->resultStr = (char *)malloc(output.size() + 1);
        memcpy(oc->resultStr, output.c_str(), output.size());
        oc->resultStr[output.size()] = '\0';
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            OsWake(api, oc->langCoro, oc);
          },
          c);
      },
  });
  OsParkAndYield(api, ctx, OsCoroContextCleanup);
  return api->MakeBytes(api, "", 0);
}
LangSlot OsGetcwd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  char buf[4096];
  if (getcwd(buf, sizeof(buf)) == nullptr) {
    // getCwd failure (path > buffer, cwd deleted) is an
    // OSError, never a silent "".
    RaiseOsErrnoError(api, "OSError", "getCwd: cannot determine current directory", errno);
    return api->MakeVoid(api);
  }
  return MkStr(api, buf);
}
LangSlot OsChdir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "chDir requires a string path");
    return api->MakeVoid(api);
  }
  if (OsArgHasNul(args[0])) {
    OsRejectNul(api, "chDir: path");
    return api->MakeVoid(api);
  }
  // The gate judges the tilde-expanded path, so chdir() must see the same
  // expansion (the raw syscall would otherwise touch a literal "~" directory
  // under the cwd).
  std::string expanded = OsExpandTilde(args[0].value.strVal);
  const char *path = expanded.c_str();
#ifdef _WIN32
  // On Windows, _chdir on a file sets errno to EINVAL or ENOENT, not ENOTDIR.
  // Check with stat to give the correct NotADirectoryError.
  struct _stat64 st;
  if (_stat64(path, &st) == 0 && !(st.st_mode & _S_IFDIR)) {
    RaiseErr(api, "NotADirectoryError", "chDir: path is not a directory");
    return api->MakeVoid(api);
  }
#endif
  if (chdir(path) != 0) {
    int err = errno;
    if (err == ENOENT) {
      RaiseOsErrnoError(api, "FileNotFoundError", "chDir: directory does not exist", err);
    } else if (err == EACCES) {
      RaiseOsErrnoError(api, "PermissionError", "chDir: permission denied", err);
    } else if (err == ENOTDIR) {
      RaiseOsErrnoError(api, "NotADirectoryError", "chDir: path is not a directory", err);
    } else {
      RaiseOsErrnoError(api, "OSError", "chDir: failed to change directory", err);
    }
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
// ---------- temporary-directory family ----------
//
// std::filesystem::temp_directory_path resolves the system scratch area the
// same way the runtime's own infrastructure does (pack.cc, the crash-dump
// resolver): POSIX consults TMPDIR and falls back through the standard temp
// locations, Windows wraps GetTempPathW. The resolved value is stable for
// the process lifetime on every platform, so scripts no longer hand-roll
// the TMPDIR/TEMP/TMP fallback chain.
// Narrow UTF-8 slot from a filesystem path: u8string() yields std::u8string
// under the MSVC C++20 arm and std::string under the POSIX C++17 arm; the
// iterator-pair copy normalizes both to a narrow UTF-8 buffer (the same
// shape the staticFile root-containment comparison uses).
static LangSlot OsSlotFromPath(LangModuleApi *api, const std::filesystem::path &p) {
  auto bytes = p.u8string();
  return MkStr(api, std::string(bytes.begin(), bytes.end()).c_str());
}
static bool OsResolveTempBase(LangModuleApi *api, std::filesystem::path &out) {
  std::error_code ec;
  std::filesystem::path base;
  const LangPolicyApi *vmApi = api->policy;
  const char *configuredRoot = nullptr;
  if (vmApi != nullptr && vmApi->GetTempRoot != nullptr) {
    configuredRoot = vmApi->GetTempRoot(api);
  }
  if (configuredRoot != nullptr && configuredRoot[0] != '\0') {
    base = std::filesystem::u8path(configuredRoot);
    if (!std::filesystem::exists(base, ec)) {
      std::filesystem::create_directories(base, ec);
    }
    if (ec || !std::filesystem::is_directory(base, ec) || ec) {
      RaiseOsErrnoError(api, "OSError", "tmpDir: cannot prepare the configured temporary directory",
                        ec ? ec.value() : ENOENT);
      return false;
    }
    base = std::filesystem::weakly_canonical(base, ec);
  } else {
    base = std::filesystem::temp_directory_path(ec);
  }
  if (ec || base.empty()) {
    RaiseOsErrnoError(api, "OSError", "tmpDir: cannot resolve the system temporary directory",
                      ec ? ec.value() : ENOENT);
    return false;
  }
  // macOS exports TMPDIR with a trailing separator and the resolver passes
  // it through verbatim; normalize to the canonical no-trailing-separator
  // form so the base composes with prefixed joins and string comparisons
  // the same way on every platform (a lone root keeps its separator).
  if (base.has_relative_path() && base.filename().empty()) {
    base = base.parent_path();
  }
  out = base;
  return true;
}
// Optional prefix argument shared by mkTmpDir/mkTmpFile: void keeps the
// "al_" default. A prefix carrying path separators would move the entry
// outside the resolved temp directory, defeating the family's containment
// contract, so separators are rejected outright.
static bool OsTmpPrefixArg(LangModuleApi *api, const LangSlot *args, int argc, std::string &prefix) {
  prefix = "al_";
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID) {
    if (args[0].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "mkTmpDir/mkTmpFile prefix must be a string");
      return false;
    }
    if (OsArgHasNul(args[0])) {
      OsRejectNul(api, "mkTmpDir/mkTmpFile prefix");
      return false;
    }
    prefix = args[0].value.strVal;
    if (prefix.find('/') != std::string::npos || prefix.find('\\') != std::string::npos || prefix == "." ||
        prefix == "..") {
      RaiseErr(api, "ValueError", "mkTmpDir/mkTmpFile prefix must not contain path separators");
      return false;
    }
  }
  return true;
}
static uint64_t OsTmpRandom64(LangModuleApi *api) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->NextRandomU64 != nullptr) {
    return vmApi->NextRandomU64(api);
  }
  std::random_device rd;
  return (static_cast<uint64_t>(rd()) << 32) ^ rd();
}
LangSlot OsTmpDir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  std::filesystem::path base;
  if (!OsResolveTempBase(api, base)) {
    return api->MakeVoid(api);
  }
  return OsSlotFromPath(api, base);
}
LangSlot OsMkTmpDir(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::string prefix;
  if (!OsTmpPrefixArg(api, args, argc, prefix)) {
    return api->MakeVoid(api);
  }
  std::filesystem::path base;
  if (!OsResolveTempBase(api, base)) {
    return api->MakeVoid(api);
  }
  std::mt19937_64 gen(OsTmpRandom64(api));
  for (int attempt = 0; attempt < 64; ++attempt) {
    char suffix[24];
    std::snprintf(suffix, sizeof(suffix), "%016llx", (unsigned long long)(gen() ^ attempt));
    std::filesystem::path candidate = base / (prefix + suffix);
    std::error_code ec;
    bool created = std::filesystem::create_directory(candidate, ec);
    if (!ec) {
      if (created) {
#ifndef _WIN32
        std::error_code permEc;
        std::filesystem::permissions(candidate, std::filesystem::perms::owner_all, permEc);
#endif
        return OsSlotFromPath(api, candidate);
      }
      // Already existed as a directory: name collision, retry fresh.
      continue;
    }
    if (ec != std::errc::file_exists) {
      RaiseOsErrnoError(api, "OSError", "mkTmpDir: failed to create the temporary directory", ec.value());
      return api->MakeVoid(api);
    }
    // file_exists: retry with a fresh suffix.
  }
  RaiseErr(api, "OSError", "mkTmpDir: could not allocate a unique directory name");
  return api->MakeVoid(api);
}
LangSlot OsMkTmpFile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::string prefix;
  if (!OsTmpPrefixArg(api, args, argc, prefix)) {
    return api->MakeVoid(api);
  }
  std::filesystem::path base;
  if (!OsResolveTempBase(api, base)) {
    return api->MakeVoid(api);
  }
  std::mt19937_64 gen(OsTmpRandom64(api));
  for (int attempt = 0; attempt < 64; ++attempt) {
    char suffix[24];
    std::snprintf(suffix, sizeof(suffix), "%016llx", (unsigned long long)(gen() ^ attempt));
    std::filesystem::path candidate = base / (prefix + suffix);
#ifdef _WIN32
    HANDLE h = CreateFileW(candidate.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      CloseHandle(h);
      return OsSlotFromPath(api, candidate);
    }
    DWORD werr = GetLastError();
    if (werr != ERROR_FILE_EXISTS) {
      RaiseOsErrnoError(api, "OSError", "mkTmpFile: failed to create the temporary file", (int)werr);
      return api->MakeVoid(api);
    }
#else
    int fd = open(candidate.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd >= 0) {
      close(fd);
      return OsSlotFromPath(api, candidate);
    }
    int err = errno;
    if (err != EEXIST) {
      RaiseOsErrnoError(api, "OSError", "mkTmpFile: failed to create the temporary file", err);
      return api->MakeVoid(api);
    }
#endif
    // Name collision: retry with a fresh suffix.
  }
  RaiseErr(api, "OSError", "mkTmpFile: could not allocate a unique file name");
  return api->MakeVoid(api);
}
LangSlot OsUname(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
#ifdef _WIN32
  api->Set(api, dict, MkStr(api, "sysname"), MkStr(api, "Windows"), LANG_SET_PUT);
  wchar_t computerName[MAX_COMPUTERNAME_LENGTH + 1];
  DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
  if (GetComputerNameW(computerName, &size)) {
    // Worst case: MAX_COMPUTERNAME_LENGTH (15) wide chars, each expanding to
    // 4 UTF-8 bytes, plus the null terminator WideCharToMultiByte writes. The
    // old 16-byte buffer overflowed for 15-char ASCII hostnames (len includes
    // the null, so buf[len] wrote 1 byte past the end) and for any non-ASCII
    // hostname (UTF-8 expands 2-4x).
    char buf[MAX_COMPUTERNAME_LENGTH * 4 + 1];
    int len = WideCharToMultiByte(CP_UTF8, 0, computerName, -1, buf, static_cast<int>(sizeof(buf)), nullptr, nullptr);
    if (len > 0 && len < static_cast<int>(sizeof(buf))) {
      api->Set(api, dict, MkStr(api, "nodename"), MkStr(api, buf), LANG_SET_PUT);
    } else {
      // Raw fprintf, not lang::log: native modules deliberately do not link
      // against liblang (LangApi pointer only), so the logger core is not
      // reachable here. Win32-only degradation path.
      fprintf(stderr, "[OsUname] WideCharToMultiByte failed or truncated: len=%d bufSize=%d err=%lu\n", len,
              static_cast<int>(sizeof(buf)), static_cast<unsigned long>(GetLastError()));
      api->Set(api, dict, MkStr(api, "nodename"), api->MakeString(api, "", 0), LANG_SET_PUT);
    }
  } else {
    // Raw fprintf, see the module-linkage note above.
    fprintf(stderr, "[OsUname] GetComputerNameW failed: err=%lu\n", static_cast<unsigned long>(GetLastError()));
    api->Set(api, dict, MkStr(api, "nodename"), api->MakeString(api, "", 0), LANG_SET_PUT);
  }
  OSVERSIONINFOW osvi;
  ZeroMemory(&osvi, sizeof(osvi));
  osvi.dwOSVersionInfoSize = sizeof(osvi);
#pragma warning(push)
#pragma warning(disable : 4996)
  if (GetVersionExW(&osvi)) {
#pragma warning(pop)
    // Largest formatted value is "4294967295.4294967295" (21 chars) plus the
    // null terminator snprintf writes, so 32 bytes is sufficient.
    char buf[32];
    snprintf(buf, sizeof(buf), "%lu.%lu", osvi.dwMajorVersion, osvi.dwMinorVersion);
    api->Set(api, dict, MkStr(api, "release"), MkStr(api, buf), LANG_SET_PUT);
    snprintf(buf, sizeof(buf), "%lu", osvi.dwBuildNumber);
    api->Set(api, dict, MkStr(api, "version"), MkStr(api, buf), LANG_SET_PUT);
  } else {
    api->Set(api, dict, MkStr(api, "release"), api->MakeString(api, "", 0), LANG_SET_PUT);
    api->Set(api, dict, MkStr(api, "version"), api->MakeString(api, "", 0), LANG_SET_PUT);
  }
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  const char *arch = "unknown";
  switch (si.wProcessorArchitecture) {
    case PROCESSOR_ARCHITECTURE_AMD64:
      arch = "x86_64";
      break;
    case PROCESSOR_ARCHITECTURE_INTEL:
      arch = "x86";
      break;
    case PROCESSOR_ARCHITECTURE_ARM64:
      arch = "aarch64";
      break;
    case PROCESSOR_ARCHITECTURE_ARM:
      arch = "arm";
      break;
  }
  api->Set(api, dict, MkStr(api, "machine"), MkStr(api, arch), LANG_SET_PUT);
#else
  struct utsname info;
  if (uname(&info) != 0) {
    return dict;
  }
  api->Set(api, dict, MkStr(api, "sysname"), MkStr(api, info.sysname), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "nodename"), MkStr(api, info.nodename), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "release"), MkStr(api, info.release), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "version"), MkStr(api, info.version), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "machine"), MkStr(api, info.machine), LANG_SET_PUT);
#endif
  return dict;
}
LangSlot OsPid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return api->MakeInt(api, static_cast<long>(getpid()));
}
LangSlot OsPpid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
#ifdef _WIN32
  // Windows returns the real parent PID. The Windows 7+
  // doc'd path is NtQueryInformationProcess (undocumented kernel32 wrapper
  // avoided); fall back to the toolhelp snapshot for robustness.
  HANDLE h = GetCurrentProcess();
  // PROCESS_BASIC_INFORMATION layout: Reserved1, PebBaseAddress, Reserved2,
  // UniqueProcessId, InheritedFromUniqueProcessId — the parent PID sits at
  // offset 0x10 (after 4 pointers + 3 reserved pointers on x64).
  typedef LONG(WINAPI * NtQueryInformationProcessFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (ntdll != nullptr) {
    auto nqip = reinterpret_cast<NtQueryInformationProcessFn>(
      reinterpret_cast<void *>(GetProcAddress(ntdll, "NtQueryInformationProcess")));
    if (nqip != nullptr) {
      unsigned char pbi[48] = {};
      ULONG retLen = 0;
      if (nqip(h, 0 /*ProcessBasicInformation*/, pbi, sizeof(pbi), &retLen) == 0 && retLen >= 0x18) {
        ULONG_PTR parentPid = 0;
        memcpy(&parentPid, pbi + 0x10, sizeof(parentPid));
        if (parentPid != 0) {
          return api->MakeInt(api, static_cast<long>(parentPid));
        }
      }
    }
  }
  // Fallback: toolhelp32 snapshot of the current process entry.
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    DWORD self = GetCurrentProcessId();
    if (Process32FirstW(snap, &pe)) {
      do {
        if (pe.th32ProcessID == self) {
          CloseHandle(snap);
          return api->MakeInt(api, static_cast<long>(pe.th32ParentProcessID));
        }
      } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
  }
  return api->MakeInt(api, -1);
#else
  return api->MakeInt(api, static_cast<long>(getppid()));
#endif
}
LangSlot OsGetTermSize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // a failed terminal-size query is an error, never a fake
  // default size (80x24 would silently corrupt any layout logic).
  if (argc > 0) {
    RaiseErr(api, "TypeError", "getTermSize takes no arguments");
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
#ifdef _WIN32
  CONSOLE_SCREEN_BUFFER_INFO csbi;
  HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hConsole == INVALID_HANDLE_VALUE || !GetConsoleScreenBufferInfo(hConsole, &csbi)) {
    RaiseErr(api, "OSError", "getTermSize: cannot determine terminal size");
    return dict;
  }
  api->Set(api, dict, MkStr(api, "cols"),
           api->MakeInt(api, static_cast<long>(csbi.srWindow.Right - csbi.srWindow.Left + 1)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "rows"),
           api->MakeInt(api, static_cast<long>(csbi.srWindow.Bottom - csbi.srWindow.Top + 1)), LANG_SET_PUT);
#else
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1) {
    RaiseOsErrnoError(api, "OSError", "getTermSize: cannot determine terminal size", errno);
    return dict;
  }
  api->Set(api, dict, MkStr(api, "cols"), api->MakeInt(api, static_cast<long>(ws.ws_col)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "rows"), api->MakeInt(api, static_cast<long>(ws.ws_row)), LANG_SET_PUT);
#endif
  return dict;
}
// os.isatty([fd]) -- true when the file descriptor is a terminal. The fd
// defaults to 0 (stdin): the user-attachment signal for launch-medium
// resolution (a redirected stdout must not flip the verdict -- getTermSize
// probes stdout and would). Never throws: a closed or unrelated fd is
// simply not a terminal.
#ifdef _WIN32
// The CRT raises the invalid-parameter handler for a descriptor outside
// its table and the default handler terminates the process outright; a
// probe of an unrelated fd must answer false instead of killing the run.
static void __cdecl OsSilentInvalidParamHandler(const wchar_t *, const wchar_t *, const wchar_t *, unsigned int,
                                                uintptr_t) {}
#endif
LangSlot OsIsatty(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc > 1) {
    RaiseErr(api, "TypeError", "isatty takes at most one argument (fd)");
    return api->MakeVoid(api);
  }
  int fd = 0;
  if (argc == 1) {
    if (args[0].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "isatty: fd must be an int");
      return api->MakeVoid(api);
    }
    // Narrow in the int64 domain: a 64-bit fd spelling truncated through
    // int wraps 2^32 to 0 and reports stdin's tty verdict for it.
    if (args[0].value.intVal > 2147483647LL) {
      RaiseErr(api, "ValueError", "isatty: fd out of range (the kernel takes a 32-bit descriptor)");
      return api->MakeVoid(api);
    }
    fd = static_cast<int>(args[0].value.intVal);
    if (fd < 0) {
      RaiseErr(api, "ValueError", "isatty: fd must be >= 0");
      return api->MakeVoid(api);
    }
  }
#ifdef _WIN32
  _invalid_parameter_handler savedHandler = _set_thread_local_invalid_parameter_handler(OsSilentInvalidParamHandler);
  bool tty = _isatty(fd) != 0;
  _set_thread_local_invalid_parameter_handler(savedHandler);
  return api->MakeBool(api, tty ? 1 : 0);
#else
  bool tty = ::isatty(fd) == 1;
  return api->MakeBool(api, tty ? 1 : 0);
#endif
}
// os.consoleOwned() -- Windows: whether the process's console was created
// FOR this process. Explorer double-clicking a console-subsystem executable
// allocates a fresh console whose process list contains exactly one entry
// (ours); an inherited console (cmd/powershell) carries the shell too; no
// console at all counts zero. POSIX has no console-ownership concept -- a
// double-clicked executable has no controlling terminal whatsoever, which
// os.isatty already reports -- so the answer there is always false.
LangSlot OsConsoleOwned(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 0) {
    RaiseErr(api, "TypeError", "consoleOwned takes no arguments");
    return api->MakeVoid(api);
  }
#ifdef _WIN32
  DWORD pid = 0;
  DWORD count = GetConsoleProcessList(&pid, 1);
  return api->MakeBool(api, count == 1 ? 1 : 0);
#else
  return api->MakeBool(api, 0);
#endif
}
// ============================================================
// New functions
// ============================================================
#ifdef _WIN32
static LangSlot UnsupportedOnWindows(LangModuleApi *api, const char *fn) {
  std::string msg = std::string(fn) + " is not supported on Windows";
  // Windows-unsupported calls carry .errno = ENOSYS.
  RaiseOsErrnoError(api, "OSError", msg.c_str(), ENOSYS);
  return api->MakeVoid(api);
}
#endif
// uid() — POSIX real user id; Windows throws OSError
LangSlot OsUid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
#ifdef _WIN32
  return UnsupportedOnWindows(api, "uid");
#else
  return api->MakeInt(api, static_cast<long>(getuid()));
#endif
}
// gid() — POSIX real group id; Windows throws OSError
LangSlot OsGid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
#ifdef _WIN32
  return UnsupportedOnWindows(api, "gid");
#else
  return api->MakeInt(api, static_cast<long>(getgid()));
#endif
}
// chmod(path, mode) — mode is a POSIX octal permission int (e.g. 420 = 0o644)
LangSlot OsChmod(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "chmod requires (path: str, mode: int)");
    return api->MakeVoid(api);
  }
  if (OsArgHasNul(args[0])) {
    OsRejectNul(api, "chmod: path");
    return api->MakeVoid(api);
  }
#ifndef _WIN32
  // The gate judges the tilde-expanded path, so chmod() must see the same
  // expansion.
  std::string expanded = OsExpandTilde(args[0].value.strVal);
  if (::chmod(expanded.c_str(), static_cast<mode_t>(args[1].value.intVal)) != 0) {
    int err = errno;
    if (err == ENOENT) {
      RaiseOsErrnoError(api, "FileNotFoundError", "chmod: path does not exist", err);
    } else if (err == EACCES) {
      RaiseOsErrnoError(api, "PermissionError", "chmod: permission denied", err);
    } else {
      RaiseOsErrnoError(api, "OSError", "chmod: failed to change permissions", err);
    }
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
#else
  std::string msg = "chmod is not supported on Windows";
  RaiseErr(api, "OSError", msg.c_str());
  return api->MakeVoid(api);
#endif
}
// kill(pid[, sig=15]) — send a signal; ESRCH -> FileNotFoundError
LangSlot OsKill(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
#ifdef _WIN32
  return UnsupportedOnWindows(api, "kill");
#else
  if (argc < 1 || args[0].type != LANG_SLOT_INT || (argc >= 2 && args[1].type != LANG_SLOT_INT)) {
    RaiseErr(api, "TypeError", "kill requires (pid: int[, signal: int])");
    return api->MakeVoid(api);
  }
  int64_t pid = args[0].value.intVal;
  int64_t sig = 15;
  if (argc >= 2) {
    sig = args[1].value.intVal;
  }
  if (pid < INT32_MIN || pid > INT32_MAX) {
    RaiseErr(api, "ValueError", "kill: pid out of range (the kernel takes a 32-bit process id)");
    return api->MakeVoid(api);
  }
  if (sig < INT32_MIN || sig > INT32_MAX) {
    RaiseErr(api, "ValueError", "kill: signal out of range (the kernel takes a 32-bit signal number)");
    return api->MakeVoid(api);
  }
  // pid 0 (own process group) and negative pids (interpreted as process
  // groups, -1 as every signalable process of the user) broadcast beyond the
  // named target; process-group semantics are not exposed here. The one
  // exception is a governed run signaling the process group of a child it
  // created: the call boundary has already authorized that target.
  const LangPolicyApi *vmApi = api->policy;
  const bool managedGroup = pid < 0 && pid != -1 && vmApi != nullptr && vmApi->IsGovernedRun != nullptr &&
                            vmApi->IsGovernedRun(api) != 0 && vmApi->IsManagedProcess != nullptr &&
                            vmApi->IsManagedProcess(api, static_cast<long>(-pid)) != 0;
  if (pid <= 0 && !managedGroup) {
    RaiseErr(api, "ValueError", "kill: pid must be a positive process id (process-group forms are not available)");
    return api->MakeVoid(api);
  }
  if (kill(static_cast<pid_t>(pid), static_cast<int>(sig)) != 0) {
    int err = errno;
    if (err == ESRCH) {
      RaiseOsErrnoError(api, "FileNotFoundError", "kill: no such process", err);
    } else if (err == EPERM) {
      RaiseOsErrnoError(api, "PermissionError", "kill: operation not permitted", err);
    } else {
      RaiseOsErrnoError(api, "OSError", "kill: failed to send signal", err);
    }
    return api->MakeVoid(api);
  }
  if (sig != 0) {
    if (vmApi != nullptr && vmApi->EmitEvent != nullptr) {
      std::string details = "{\"pid\":" + std::to_string(pid) + ",\"signal\":" + std::to_string(sig) + "}";
      vmApi->EmitEvent(api, "process_signal", details.c_str());
    }
  }
  return api->MakeVoid(api);
#endif
}
// sleep(seconds) — alias of time.sleep with unified seconds semantics.
// Mirrors the time module's coroutine-aware implementation using the event
// loop timer when available, thread sleep otherwise.
// Event-loop timer wake for the coroutine sleep (same contract as
// time.sleep's timer path): the blocking pool holds only four workers
// shared with system/popen/wait/pty reads, so a resident sleep there
// delayed every other blocking task by its whole duration.
static void OnOsSleepExpired(void *ctx) {
  auto *oc = (OsAsyncContext *)ctx;
  auto *api = (LangModuleApi *)oc->langApi;
  OsWake(api, oc->langCoro, oc);
  // Stop the event loop so the blocking pump returns to RunCoroUntilDone.
  // The timer handle stays in oc->timerHandle: a fired one-shot still owns
  // its handle, and the resume/cleanup paths below DelTimer it (which frees
  // it) before the context is released.
  api->loop->Stop(api);
}
// Normal-exit cleanup (frame died while parked): cancel the armed wake
// source and free.
static void OsSleepCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  auto *oc = (OsAsyncContext *)info->ctx;
  if (oc == nullptr) {
    return;
  }
  if (oc->timerHandle != nullptr) {
    CoroCompletionHub::Instance().DelTimer(oc->timerHandle.exchange(nullptr));
  }
  OsAsyncContextFree(oc);
}
// Cancel-time abandon: the timer owns this sleep's single wake source -
// cancel it and free (mirrors TimeParkAbandon).
static void OsSleepParkAbandon(LangModuleApi *api, const LangParkInfo *info) {
  auto *oc = (OsAsyncContext *)info->ctx;
  if (oc == nullptr) {
    return;
  }
  oc->langCoro = nullptr;
  if (oc->timerHandle != nullptr) {
    CoroCompletionHub::Instance().DelTimer(oc->timerHandle.exchange(nullptr));
    OsAsyncContextFree(oc);
  }
}
LangSlot OsSleep(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (api->coro->ResumeContext(api) != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->coro->ResumeContext(api);
    // Same armed-wake-source rule as time.sleep's resume path: a cancel
    // force-wake beats the timer, so cancel it before freeing.
    if (ctx->timerHandle != nullptr) {
      CoroCompletionHub::Instance().DelTimer(ctx->timerHandle.exchange(nullptr));
    }
    OsAsyncContextFree(ctx);
    return api->MakeVoid(api);
  }
  if (argc < 1 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", "sleep requires a number of seconds");
    return api->MakeVoid(api);
  }
  double secs = args[0].type == LANG_SLOT_FLOAT ? args[0].value.floatVal : static_cast<double>(args[0].value.intVal);
  if (secs < 0) {
    RaiseErr(api, "ValueError", "sleep: delay must not be negative");
    return api->MakeVoid(api);
  }
  if (api->coro->Frame(api) == nullptr) {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->IsVirtualClock != nullptr && vmApi->IsVirtualClock(api) != 0 &&
        vmApi->WaitVirtualMs != nullptr) {
      uint64_t ms = static_cast<uint64_t>(secs * 1000.0 + 0.5);
      if (ms == 0) {
        ms = 1;
      }
      vmApi->WaitVirtualMs(api, ms);
      return api->MakeVoid(api);
    }
    // Finalizer/embedder sleep: a wait-point bracket for executor contexts
    // (no-op inside a running collect and off executors).
    api->vm->BeginNativeWait(api);
    std::this_thread::sleep_for(std::chrono::duration<double>(secs));
    api->vm->EndNativeWait(api);
    return api->MakeVoid(api);
  }
  uint32_t delayMs = (uint32_t)(secs * 1000.0);
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  CoroCompletionHub::Instance().Initialize(api);
  if (CoroCompletionHub::Instance().IsEventLoopMode()) {
    // Event-loop mode: a zero-worker timer, exactly like time.sleep.
    ctx->timerHandle = CoroCompletionHub::Instance().AddTimer(delayMs, OnOsSleepExpired, ctx);
    LangParkOpts sleepOpts{};
    sleepOpts.structSize = sizeof(LangParkOpts);
    sleepOpts.ioContext = ctx;
    sleepOpts.cleanup = OsSleepCoroContextCleanup;
    sleepOpts.abandon = OsSleepParkAbandon;
    int sleepResumed = LANG_RESUMED;
    if (api->coro->Park(api, &sleepOpts, &sleepResumed) != LANG_OK) {
      // A nested-native park refusal: the pending RuntimeError is raised at
      // the call boundary; return MakeVoid without further VM calls.
      return api->MakeVoid(api);
    }
    return api->MakeVoid(api);
  }
  // Standalone mode: pool sleep (no event loop to arm a timer on).
  ctx->resultInt = static_cast<long>(delayMs);  // ms delay for the thread-pool path
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        std::this_thread::sleep_for(std::chrono::milliseconds(oc->resultInt));
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            OsWake(api, oc->langCoro, oc);
          },
          c);
      },
  });
  OsParkAndYield(api, ctx, OsCoroContextCleanup);
  return api->MakeVoid(api);
}
// hostname() — host name string
LangSlot OsHostname(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
#ifdef _WIN32
  wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
  DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
  if (!GetComputerNameW(name, &size)) {
    RaiseOsErrnoError(api, "OSError", "hostname: failed to query computer name", static_cast<int>(GetLastError()));
    return api->MakeVoid(api);
  }
  char buf[MAX_COMPUTERNAME_LENGTH * 4 + 1];
  int len = WideCharToMultiByte(CP_UTF8, 0, name, -1, buf, static_cast<int>(sizeof(buf)), nullptr, nullptr);
  if (len <= 0) {
    RaiseOsErrnoError(api, "OSError", "hostname: conversion failed", static_cast<int>(GetLastError()));
    return api->MakeVoid(api);
  }
  return MkStr(api, buf);
#else
  char buf[256];
  if (gethostname(buf, sizeof(buf)) != 0) {
    RaiseOsErrnoError(api, "OSError", "hostname: failed to query host name", errno);
    return api->MakeVoid(api);
  }
  return MkStr(api, buf);
#endif
}
// Monotonic clock in milliseconds (spawn finalize grace pacing).
static double OsSpawnNowMs(void) {
  return static_cast<double>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
static std::string OsProcJsonArray(const std::vector<std::string> &items) {
  std::string out = "[";
  for (size_t i = 0; i < items.size(); ++i) {
    if (i > 0) {
      out += ",";
    }
    out += ModuleJsonString(items[i]);
  }
  out += "]";
  return out;
}
static std::string OsProcJsonEscape(const std::string &s) { return ModuleJsonEscape(s); }

static void OsProcEmit(LangModuleApi *api, const char *type, const std::string &details) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->EmitEvent != nullptr) {
    vmApi->EmitEvent(api, type, details.c_str());
  }
}
static std::mutex g_osProcAliveMutex;
static std::map<long, std::shared_ptr<std::atomic<bool>>> g_osProcAlive;
static std::shared_ptr<std::atomic<bool>> OsProcTrackAlive(long pid) {
  auto state = std::make_shared<std::atomic<bool>>(true);
  std::lock_guard<std::mutex> lock(g_osProcAliveMutex);
  g_osProcAlive[pid] = state;
  return state;
}
static void OsProcMarkDead(long pid, const std::shared_ptr<std::atomic<bool>> &state) {
  if (state != nullptr) {
    state->store(false, std::memory_order_release);
  }
  std::lock_guard<std::mutex> lock(g_osProcAliveMutex);
  auto it = g_osProcAlive.find(pid);
  if (it != g_osProcAlive.end() && (state == nullptr || it->second == state)) {
    g_osProcAlive.erase(it);
  }
}
// ========== os.spawn: bidirectional child pipes (SPIKE-A5 primitive) =======
// One primitive for protocol IPC over child stdio (LSP JSON-RPC): spawn with
// stdin/stdout pipes, non-blocking stdout drain, blocking stdin writes and a
// blocking reaper -- the blocking ops run dual-mode (yield inside a coroutine,
// synchronous under a native wait point otherwise), matching popen/system.
// stdout decodes leniently: a JSON-RPC frame boundary can split a UTF-8
// sequence, so read() substitutes U+FFFD instead of throwing; readBytes()
// hands out the raw drain for byte-exact framing.
#ifndef _WIN32
static int SpawnFd(LangModuleApi *api, void *obj, const char *name) {
  LangSlot fdSlot = api->Get(api, LangSlotObject(obj), api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
  if (fdSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<int>(fdSlot.value.intVal);
}
static pid_t SpawnPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), LANG_READ_HAND_OUT);
  if (pidSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<pid_t>(pidSlot.value.intVal);
}
// Blocking reap with the wait-endpoint group reclaim: a governed run must
// not leave the child's background descendants behind. The child's exit is
// observed unreaped (WNOWAIT) while the group dies, so the unreaped leader
// keeps its pid allocated and the group id cannot belong to an unrelated
// process. Returns the 128+signal code for a signaled child, or -1 when the
// status cannot be collected.
static int OsProcBlockingReapWithGroupKill(LangModuleApi *api, pid_t childPid) {
  const LangPolicyApi *vmApi = api->policy;
  const bool governed = vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0;
  siginfo_t info;
  memset(&info, 0, sizeof(info));
  for (;;) {
    if (waitid(P_PID, childPid, &info, WEXITED | WNOWAIT) == 0) {
      break;
    }
    if (errno != EINTR) {
      return -1;
    }
  }
  if (governed) {
    kill(static_cast<pid_t>(-childPid), SIGKILL);
  }
  int status = 0;
  for (;;) {
    const pid_t r = waitpid(childPid, &status, 0);
    if (r == childPid) {
      return WIFEXITED(status) ? WEXITSTATUS(status) : (WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1);
    }
    if (r < 0 && errno != EINTR) {
      return -1;
    }
  }
}
// One waitpid(WNOHANG) probe; caches the verdict on the object. Returns
// -1 when still running, else the exit code.
static int SpawnProbeExit(LangModuleApi *api, void *obj) {
  pid_t childPid = SpawnPid(api, obj);
  if (childPid <= 0) {
    // Already reaped: the cached code is the answer.
    LangSlot codeSlot =
      api->Get(api, LangSlotObject(obj), api->MakeString(api, "__exitCode", strlen("__exitCode")), LANG_READ_HAND_OUT);
    if (codeSlot.type == LANG_SLOT_INT) {
      return static_cast<int>(codeSlot.value.intVal);
    }
    return -1;
  }
  // Observe the exit without reaping (WNOWAIT keeps the pid allocated), so
  // the wait-endpoint group reclaim cannot reach an unrelated process that
  // received the same number.
  siginfo_t info;
  memset(&info, 0, sizeof(info));
  if (waitid(P_PID, childPid, &info, WEXITED | WNOWAIT | WNOHANG) != 0 || info.si_pid != childPid) {
    return -1;
  }
  int code = OsProcBlockingReapWithGroupKill(api, childPid);
  if (code < 0) {
    return -1;
  }
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exitCode", strlen("__exitCode")), api->MakeInt(api, code),
           LANG_SET_PUT);
  OsProcMarkDead(static_cast<long>(childPid), nullptr);
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
      vmApi->UnregisterManagedProcess(api, static_cast<long>(childPid));
    }
  }
  OsProcEmit(api, "process_exit",
             "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"exitCode\":" + std::to_string(code) +
               ",\"source\":\"spawn\"}");
  return code;
}
// Close the child-side pipe ends after exit; idempotent.
static void SpawnCloseFds(LangModuleApi *api, void *obj) {
  int inFd = SpawnFd(api, obj, "__stdinFd");
  if (inFd >= 0) {
    close(inFd);
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__stdinFd", strlen("__stdinFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
  int outFd = SpawnFd(api, obj, "__stdoutFd");
  if (outFd >= 0) {
    close(outFd);
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__stdoutFd", strlen("__stdoutFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
}
// The write side may block on a full pipe (the child protocol reads on
// demand). Coroutine context dispatches the full-write loop to the blocking
// queue and yields; the resume extracts the verdict.
static LangSlot SpawnWritePayload(LangModuleApi *api, void *self, const char *data, size_t total);
LangSlot OsSpawnWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // The resume branch stays FIRST (the dual-mode contract the resume_free
  // UT pins): arg validation may only run in a fresh call.
  if (api->coro->ResumeContext(api) != nullptr) {
    return SpawnWritePayload(api, LangReceiverPtr(api), "", 0);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "spawn.write requires a string");
    return api->MakeVoid(api);
  }
  // write() is the TEXT contract: the native slot boundary flattens strings
  // to C strings, so an embedded NUL truncates the payload (pinned by the
  // spawn-edges test). Binary payloads take writeBytes.
  return SpawnWritePayload(api, LangReceiverPtr(api), args[0].value.strVal, strlen(args[0].value.strVal));
}
LangSlot OsSpawnWriteBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (api->coro->ResumeContext(api) != nullptr) {
    return SpawnWritePayload(api, LangReceiverPtr(api), "", 0);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_BYTES) {
    RaiseErr(api, "TypeError", "spawn.writeBytes requires bytes");
    return api->MakeVoid(api);
  }
  const auto *buf = static_cast<const LangBytesBuffer *>(args[0].value.ptrVal);
  return SpawnWritePayload(api, LangReceiverPtr(api), buf->data, buf->len);
}
static LangSlot SpawnWritePayload(LangModuleApi *api, void *self, const char *data, size_t total) {
  if (api->coro->ResumeContext(api) != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->coro->ResumeContext(api);
    std::string msgCopy;
    if (ctx->errorMsg != nullptr) {
      msgCopy = ctx->errorMsg;
    }
    OsAsyncContextFree(ctx);
    if (!msgCopy.empty()) {
      RaiseErr(api, "OSError", msgCopy.c_str());
      return api->MakeVoid(api);
    }
    return api->MakeVoid(api);
  }
  int inFd = SpawnFd(api, self, "__stdinFd");
  if (inFd < 0) {
    RaiseErr(api, "OSError", "spawn.write: stdin is closed");
    return api->MakeVoid(api);
  }
  if (total == 0) {
    return api->MakeVoid(api);
  }
  if (api->coro->Frame(api) == nullptr) {
    api->vm->BeginNativeWait(api);
    size_t off = 0;
    int writeErr = 0;
    while (off < total) {
      ssize_t n = ::write(inFd, data + off, total - off);
      if (n > 0) {
        off += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      writeErr = (n < 0 && errno == EPIPE) ? 1 : 2;
      break;
    }
    api->vm->EndNativeWait(api);
    if (writeErr == 1) {
      RaiseErr(api, "OSError", "spawn.write: broken pipe (child exited)");
    } else if (writeErr == 2) {
      RaiseErr(api, "OSError", "spawn.write: write failed");
    }
    return api->MakeVoid(api);
  }
  // Coroutine context: blocking write on a worker, then resume. malloc+copy
  // (not strdup): the payload may carry NULs (the writeBytes contract).
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->fd = inFd;
  ctx->resultStr = static_cast<char *>(malloc(total));
  memcpy(ctx->resultStr, data, total);
  ctx->resultStrLen = total;
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        size_t off = 0;
        while (off < static_cast<size_t>(oc->resultStrLen)) {
          ssize_t n = ::write(oc->fd, oc->resultStr + off, static_cast<size_t>(oc->resultStrLen) - off);
          if (n > 0) {
            off += static_cast<size_t>(n);
            continue;
          }
          if (n < 0 && errno == EINTR) {
            continue;
          }
          oc->errorMsg =
            strdup(errno == EPIPE ? "spawn.write: broken pipe (child exited)" : "spawn.write: write failed");
          break;
        }
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            OsWake(api, oc->langCoro, oc);
          },
          c);
      },
  });
  OsParkAndYield(api, ctx, OsCoroContextCleanup);
  return api->MakeVoid(api);
}
static void OsSpawnRecordExit(LangModuleApi *api, pid_t childPid, int code) {
  if (childPid <= 0) {
    return;
  }
  OsProcMarkDead(static_cast<long>(childPid), nullptr);
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, static_cast<long>(childPid));
  }
  OsProcEmit(api, "process_exit",
             "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"exitCode\":" + std::to_string(code) +
               ",\"source\":\"spawn\"}");
}
// The reaper: blocking waitpid with the dual-mode bracket.
LangSlot OsSpawnWait(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot selfSlot = api->Receiver(api);
  void *self = LangSlotPtr(&selfSlot);
  if (argc != 0) {
    RaiseErr(api, "TypeError", "spawn.wait takes no arguments");
    return api->MakeVoid(api);
  }
  // Resume: the worker reaped the child; commit the verdict to the object.
  if (api->coro->ResumeContext(api) != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->coro->ResumeContext(api);
    if (ctx->errorMsg != nullptr) {
      std::string msg(ctx->errorMsg);
      int reapErr = ctx->errnoVal;
      pid_t failedPid = static_cast<pid_t>(ctx->fd);
      OsAsyncContextFree(ctx);
      OsProcEmit(
        api, "process_reap_failed",
        "{\"pid\":" + std::to_string(static_cast<long>(failedPid)) + ",\"errno\":" + std::to_string(reapErr) + "}");
      RaiseErr(api, "OSError", msg.c_str());
      return api->MakeInt(api, -1);
    }
    int code = static_cast<int>(ctx->resultInt);
    pid_t childPid = static_cast<pid_t>(ctx->fd);
    OsAsyncContextFree(ctx);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exitCode", strlen("__exitCode")),
             api->MakeInt(api, code), LANG_SET_PUT);
    OsSpawnRecordExit(api, childPid, code);
    SpawnCloseFds(api, self);
    return api->MakeInt(api, code);
  }
  // Fast path: already reaped (exited() or wait() ran earlier).
  int probed = SpawnProbeExit(api, self);
  if (probed >= 0) {
    SpawnCloseFds(api, self);
    return api->MakeInt(api, probed);
  }
  pid_t childPid = SpawnPid(api, self);
  if (childPid <= 0) {
    RaiseErr(api, "OSError", "spawn.wait: no running child");
    return api->MakeInt(api, -1);
  }
  if (api->coro->Frame(api) == nullptr) {
    api->vm->BeginNativeWait(api);
    int code = OsProcBlockingReapWithGroupKill(api, childPid);
    api->vm->EndNativeWait(api);
    if (code < 0) {
      RaiseErr(api, "OSError", "spawn.wait: waitpid failed");
      return api->MakeInt(api, -1);
    }
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exitCode", strlen("__exitCode")),
             api->MakeInt(api, code), LANG_SET_PUT);
    OsSpawnRecordExit(api, childPid, code);
    SpawnCloseFds(api, self);
    return api->MakeInt(api, code);
  }
  // Coroutine context: blocking waitpid on a worker, then resume.
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->fd = childPid;
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        oc->resultInt =
          OsProcBlockingReapWithGroupKill(static_cast<LangModuleApi *>(oc->langApi), static_cast<pid_t>(oc->fd));
        if (oc->resultInt < 0) {
          oc->errorMsg = strdup("spawn.wait: waitpid failed");
          oc->errnoVal = errno;
        }
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            OsWake(api, oc->langCoro, oc);
          },
          c);
      },
  });
  // Suspension point: the resume re-enters at the top with resumeContext
  // and everything below never runs on the normal path.
  OsParkAndYield(api, ctx, OsCoroContextCleanup);
  return api->MakeVoid(api);
}
// Non-blocking drain of the child's stdout. Returns "" when nothing is
// available; the fd closes itself on EOF so later calls stay "".
static LangSlot SpawnDrain(LangModuleApi *api, void *obj, bool decode) {
  int outFd = SpawnFd(api, obj, "__stdoutFd");
  if (outFd < 0) {
    return decode ? api->MakeString(api, "", 0) : api->MakeBytes(api, "", 0);
  }
  std::string out;
  char buf[8192];
  for (;;) {
    ssize_t n = ::read(outFd, buf, sizeof(buf));
    if (n > 0) {
      out.append(buf, static_cast<size_t>(n));
      // Per-call cap: a fast writer can keep the pipe non-empty forever,
      // and the drain loop would never return (unbounded accumulation on
      // the VM thread). One read() hands back at most ~1MB; the rest stays
      // in the pipe for the next call (the protocol-IPC read loop in the
      // SPEC accumulates across calls).
      if (out.size() >= 1024 * 1024) {
        break;
      }
      if (static_cast<size_t>(n) < sizeof(buf)) {
        // Likely drained for now; one more probe keeps large payloads
        // from waiting for the next tick.
        struct pollfd pfd = {outFd, POLLIN, 0};
        if (poll(&pfd, 1, 0) <= 0) {
          break;
        }
        continue;
      }
      continue;
    }
    if (n == 0) {
      // EOF: the child closed stdout (usually exiting).
      close(outFd);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__stdoutFd", strlen("__stdoutFd")),
               api->MakeInt(api, -1), LANG_SET_PUT);
      break;
    }
    if (errno == EINTR) {
      continue;
    }
    // EAGAIN: nothing available right now.
    break;
  }
  if (out.empty()) {
    return decode ? api->MakeString(api, "", 0) : api->MakeBytes(api, "", 0);
  }
  if (decode) {
    // Lenient decode: protocol framing can split a UTF-8 sequence across
    // reads; substitute U+FFFD instead of throwing mid-stream.
    std::string clean;
    clean.reserve(out.size());
    size_t i = 0;
    while (i < out.size()) {
      unsigned char c = static_cast<unsigned char>(out[i]);
      size_t len = 0;
      if (c < 0x80) {
        len = 1;
      } else if ((c & 0xE0) == 0xC0) {
        len = 2;
      } else if ((c & 0xF0) == 0xE0) {
        len = 3;
      } else if ((c & 0xF8) == 0xF0) {
        len = 4;
      }
      bool ok = len > 0 && i + len <= out.size();
      if (ok) {
        for (size_t k = 1; k < len; ++k) {
          if ((static_cast<unsigned char>(out[i + k]) & 0xC0) != 0x80) {
            ok = false;
            break;
          }
        }
      }
      if (ok) {
        clean.append(out, i, len);
        i += len;
      } else {
        clean += "\xEF\xBF\xBD";
        i += 1;
      }
    }
    if (clean.find('\0') != std::string::npos) {
      // The text view cannot carry an embedded NUL (MakeString is C-string
      // bounded); refuse instead of silently truncating the stream.
      RaiseErr(api, "ValueError", "spawn read: output contains NUL bytes (use readBytes)");
      return api->MakeString(api, "", 0);
    }
    return api->MakeString(api, clean.data(), clean.size());
  }
  return api->MakeBytes(api, out.data(), out.size());
}
LangSlot OsSpawnRead(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return SpawnDrain(api, LangReceiverPtr(api), true);
}
LangSlot OsSpawnReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return SpawnDrain(api, LangReceiverPtr(api), false);
}
LangSlot OsSpawnCloseStdin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  int inFd = SpawnFd(api, obj, "__stdinFd");
  if (inFd >= 0) {
    close(inFd);
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__stdinFd", strlen("__stdinFd")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
  return api->MakeVoid(api);
}
LangSlot OsSpawnExited(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SpawnProbeExit(api, LangReceiverPtr(api));
  // Report the reaped verdict from the attribute, not from the probed code:
  // the code's sign is not an "observed" marker (Windows fail-fast deaths
  // carry a negative status; POSIX signal deaths map to 128+sig, but the
  // attribute is the contract on every platform).
  LangSlot exited =
    api->Get(api, api->Receiver(api), api->MakeString(api, "__exited", strlen("__exited")), LANG_READ_HAND_OUT);
  return api->MakeBool(api, exited.type == LANG_SLOT_INT && exited.value.intVal != 0 ? 1 : 0);
}
LangSlot OsSpawnExitCode(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SpawnProbeExit(api, LangReceiverPtr(api));
  LangSlot exited =
    api->Get(api, api->Receiver(api), api->MakeString(api, "__exited", strlen("__exited")), LANG_READ_HAND_OUT);
  if (!(exited.type == LANG_SLOT_INT && exited.value.intVal != 0)) {
    return api->MakeVoid(api);
  }
  LangSlot code =
    api->Get(api, api->Receiver(api), api->MakeString(api, "__exitCode", strlen("__exitCode")), LANG_READ_HAND_OUT);
  if (code.type != LANG_SLOT_INT) {
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, code.value.intVal);
}
LangSlot OsSpawnPid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  pid_t childPid = SpawnPid(api, LangReceiverPtr(api));
  return api->MakeInt(api, static_cast<long>(childPid));
}
// Finalize: close fds and make sure no zombie survives a collected handle.
// A still-running child at collection time gets SIGTERM and a short
// WNOHANG grace, then SIGKILL -- the same contract as pty's finalize.
LangSlot OsSpawnFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  pid_t childPid = SpawnPid(api, obj);
  if (childPid > 0) {
    int probed = SpawnProbeExit(api, obj);
    if (probed < 0) {
      kill(-childPid, SIGTERM);
      kill(childPid, SIGTERM);
      double deadline = OsSpawnNowMs() + 1000.0;
      int status = 0;
      bool reaped = false;
      for (;;) {
        pid_t r = waitpid(childPid, &status, WNOHANG);
        if (r == childPid) {
          reaped = true;
          break;
        }
        if (r == -1 || OsSpawnNowMs() >= deadline) {
          break;
        }
        struct timespec ts = {0, 20 * 1000 * 1000};
        nanosleep(&ts, nullptr);
      }
      if (!reaped) {
        kill(-childPid, SIGKILL);
        kill(childPid, SIGKILL);
        do {
          pid_t r = waitpid(childPid, &status, 0);
          if (r == -1 && errno == EINTR) {
            continue;
          }
          break;
        } while (true);
      }
      OsProcMarkDead(static_cast<long>(childPid), nullptr);
      {
        const LangPolicyApi *vmApi = api->policy;
        if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
          vmApi->UnregisterManagedProcess(api, static_cast<long>(childPid));
        }
      }
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")),
               api->MakeInt(api, -1), LANG_SET_PUT);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
               LANG_SET_PUT);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exitCode", strlen("__exitCode")),
               api->MakeInt(api, reaped && WIFEXITED(status) ? WEXITSTATUS(status) : -1), LANG_SET_PUT);
    }
  }
  SpawnCloseFds(api, obj);
  return api->MakeVoid(api);
}
#endif  // _POSIX spawn block
#ifndef _WIN32
static std::string OsProcBuildEnvValue(const ProcessLaunchOptions &opts, const char *name) {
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
static std::string OsProcResolveExecutable(const std::string &exe, const ProcessLaunchOptions &opts) {
  if (exe.find('/') != std::string::npos) {
    return exe;
  }
  std::string path = OsProcBuildEnvValue(opts, "PATH");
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
static std::vector<std::string> OsProcBuildEnvStrings(const ProcessLaunchOptions &opts, LangModuleApi *api) {
  std::vector<std::string> out;
  if (!opts.clearEnv) {
    extern char **environ;
    for (char **e = environ; e != nullptr && *e != nullptr; ++e) {
      std::string entry(*e);
      size_t eq = entry.find('=');
      std::string name = eq == std::string::npos ? entry : entry.substr(0, eq);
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
    out.push_back(kv.first + "=" + kv.second);
  }
  KeepInheritedPolicyEnv(out);
  return out;
}
static long OsProcGetIntAttr(LangModuleApi *api, void *obj, const char *name, long def) {
  LangSlot s = api->Get(api, LangSlotObject(obj), api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
  return s.type == LANG_SLOT_INT ? static_cast<long>(s.value.intVal) : def;
}
static void OsProcSetIntAttr(LangModuleApi *api, void *obj, const char *name, long val) {
  api->Set(api, LangSlotObject(obj), api->MakeString(api, name, strlen(name)), api->MakeInt(api, val), LANG_SET_PUT);
}
static LangSlot OsSpawnProcessWait(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)argc;
  (void)data;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  long pid = OsProcGetIntAttr(api, obj, "__childPid", -1);
  if (pid <= 0) {
    return api->MakeInt(api, OsProcGetIntAttr(api, obj, "__exitCode", -1));
  }
  long pgid = OsProcGetIntAttr(api, obj, "__pgid", 0);
  const LangPolicyApi *vmApi = api->policy;
  const bool governed = vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0;
  int status = 0;
  long code = -1;
  // Observe the child's exit without reaping it (WNOWAIT keeps the pid
  // allocated), then reclaim the whole managed group before the final reap:
  // a governed run must not leave the child's background descendants behind,
  // and the unreaped child's pid cannot belong to an unrelated process while
  // the group dies.
  siginfo_t info;
  memset(&info, 0, sizeof(info));
  bool observed = false;
  for (;;) {
    if (waitid(P_PID, static_cast<pid_t>(pid), &info, WEXITED | WNOWAIT) == 0) {
      observed = true;
      break;
    }
    if (errno != EINTR) {
      break;
    }
  }
  if (observed) {
    if (governed && pgid > 0) {
      kill(static_cast<pid_t>(-pgid), SIGKILL);
    }
    for (;;) {
      const pid_t r = waitpid(static_cast<pid_t>(pid), &status, 0);
      if (r == static_cast<pid_t>(pid)) {
        code = WIFEXITED(status) ? WEXITSTATUS(status) : (WIFSIGNALED(status) ? -WTERMSIG(status) : -1);
        break;
      }
      if (r == -1 && errno != EINTR) {
        OsProcEmit(api, "process_reap_failed",
                   "{\"pid\":" + std::to_string(pid) + ",\"errno\":" + std::to_string(errno) + "}");
        break;
      }
    }
  } else {
    OsProcEmit(api, "process_reap_failed",
               "{\"pid\":" + std::to_string(pid) + ",\"errno\":" + std::to_string(errno) + "}");
  }
  OsProcSetIntAttr(api, obj, "__childPid", -1);
  OsProcSetIntAttr(api, obj, "__exitCode", code);
  OsProcMarkDead(pid, nullptr);
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, pid);
  }
  std::string details =
    "{\"pid\":" + std::to_string(pid) + ",\"exitCode\":" + std::to_string(code) + ",\"source\":\"spawnProcess\"}";
  OsProcEmit(api, "process_exit", details);
  return api->MakeInt(api, code);
}
static LangSlot OsSpawnProcessKill(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  long pid = OsProcGetIntAttr(api, obj, "__childPid", -1);
  if (pid <= 0) {
    return api->MakeVoid(api);
  }
  long sig = 15;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    sig = static_cast<long>(args[0].value.intVal);
  }
  long pgid = OsProcGetIntAttr(api, obj, "__pgid", 0);
  if (pgid > 0) {
    kill(static_cast<pid_t>(-pgid), static_cast<int>(sig));
  }
  kill(static_cast<pid_t>(pid), static_cast<int>(sig));
  OsProcEmit(api, "process_signal",
             "{\"pid\":" + std::to_string(pid) + ",\"signal\":" + std::to_string(sig) + ",\"group\":true}");
  return api->MakeVoid(api);
}
static LangSlot OsSpawnProcessPid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  return api->MakeInt(api, OsProcGetIntAttr(api, obj, "__childPid", -1));
}
static LangSlot OsSpawnProcessClose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  long pid = OsProcGetIntAttr(api, obj, "__childPid", -1);
  if (pid > 0) {
    long pgid = OsProcGetIntAttr(api, obj, "__pgid", 0);
    if (pgid > 0) {
      kill(static_cast<pid_t>(-pgid), SIGTERM);
    }
    kill(static_cast<pid_t>(pid), SIGTERM);
    int status = 0;
    bool reaped = false;
    for (int attempt = 0; attempt < 50; ++attempt) {
      pid_t r = waitpid(static_cast<pid_t>(pid), &status, WNOHANG);
      if (r == static_cast<pid_t>(pid)) {
        reaped = true;
        break;
      }
      if (r == -1 && errno != EINTR) {
        OsProcEmit(api, "process_reap_failed",
                   "{\"pid\":" + std::to_string(pid) + ",\"errno\":" + std::to_string(errno) + "}");
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (!reaped) {
      if (pgid > 0) {
        kill(static_cast<pid_t>(-pgid), SIGKILL);
      }
      kill(static_cast<pid_t>(pid), SIGKILL);
      for (;;) {
        pid_t r = waitpid(static_cast<pid_t>(pid), &status, 0);
        if (r == -1 && errno == EINTR) {
          continue;
        }
        if (r == static_cast<pid_t>(pid)) {
          reaped = true;
        }
        break;
      }
    }
    long code =
      reaped && WIFEXITED(status) ? WEXITSTATUS(status) : (reaped && WIFSIGNALED(status) ? -WTERMSIG(status) : -1);
    OsProcSetIntAttr(api, obj, "__childPid", -1);
    OsProcSetIntAttr(api, obj, "__exitCode", code);
    OsProcMarkDead(pid, nullptr);
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
      vmApi->UnregisterManagedProcess(api, pid);
    }
    OsProcEmit(api, "process_signal", "{\"pid\":" + std::to_string(pid) + ",\"signal\":15,\"group\":true}");
    OsProcEmit(api, "process_exit",
               "{\"pid\":" + std::to_string(pid) + ",\"exitCode\":" + std::to_string(code) + ",\"source\":\"close\"}");
  }
  (void)args;
  (void)argc;
  return api->MakeVoid(api);
}
LangSlot OsSpawnProcess(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc < 1 || args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    RaiseErr(api, "TypeError", "spawnProcess: executable must be a string");
    return api->MakeVoid(api);
  }
  std::string exe(args[0].value.strVal, args[0].strLen != 0 ? args[0].strLen : strlen(args[0].value.strVal));
  if (exe.find('\0') != std::string::npos) {
    OsRejectNul(api, "spawnProcess: executable");
    return api->MakeVoid(api);
  }
  std::vector<std::string> argv;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (!BuildSpawnArgv(api, &args[1], 1, argv, "spawnProcess", true)) {
      return api->MakeVoid(api);
    }
  }
  ProcessLaunchOptions opts;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (!ParseProcessOptions(api, args[2], &opts)) {
      return api->MakeVoid(api);
    }
    if (!opts.stderrFile.empty()) {
      // The shared option parser accepts the pty-only key; spawnProcess has
      // no stderr redirection, and silently dropping it would lose event
      // streams the caller believes are captured.
      RaiseErr(api, "TypeError", "spawnProcess does not support stderrFile (pty.spawn only)");
      return api->MakeVoid(api);
    }
  }
  if (argc > 3) {
    RaiseErr(api, "TypeError", "spawnProcess takes at most 3 arguments");
    return api->MakeVoid(api);
  }
  std::vector<std::string> childArgvStrings;
  if (opts.shell) {
    std::string command = exe;
    for (const auto &a : argv) {
      command += " " + a;
    }
    childArgvStrings = {"/bin/sh", "-c", command};
    exe = "/bin/sh";
  } else {
    childArgvStrings.push_back(exe);
    for (const auto &a : argv) {
      childArgvStrings.push_back(a);
    }
  }
  std::string resolvedExe = OsProcResolveExecutable(exe, opts);
  std::vector<std::string> envStrings = OsProcBuildEnvStrings(opts, api);
  std::vector<char *> envp;
  envp.reserve(envStrings.size() + 1);
  for (auto &e : envStrings) {
    envp.push_back(const_cast<char *>(e.c_str()));
  }
  envp.push_back(nullptr);
  std::vector<char *> childArgv;
  childArgv.reserve(childArgvStrings.size() + 1);
  for (auto &a : childArgvStrings) {
    childArgv.push_back(const_cast<char *>(a.c_str()));
  }
  childArgv.push_back(nullptr);
  const rlim_t childFsLimit = ChildFsSizeLimit(api);
  pid_t pid = fork();
  if (pid == -1) {
    RaiseErr(api, "OSError", "spawnProcess: fork failed");
    return api->MakeVoid(api);
  }
  if (pid == 0) {
    if (opts.newProcessGroup) {
      setsid();
      setpgid(0, 0);
    }
    if (!opts.cwd.empty() && chdir(opts.cwd.c_str()) != 0) {
      _exit(126);
    }
    if (!ApplyChildFsSizeLimit(childFsLimit)) {
      _exit(126);
    }
    execve(resolvedExe.c_str(), childArgv.data(), envp.data());
    _exit(127);
  }
  long pgid = opts.newProcessGroup ? static_cast<long>(pid) : 0;
  if (opts.newProcessGroup) {
    setpgid(pid, pid);
  }
  auto alive = OsProcTrackAlive(static_cast<long>(pid));
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
    vmApi->RegisterManagedProcess(api, static_cast<long>(pid), pgid);
  }
  uint64_t exeDigest = 1469598103934665603ULL;
  for (unsigned char c : resolvedExe) {
    exeDigest ^= c;
    exeDigest *= 1099511628211ULL;
  }
  std::string details = "{\"pid\":" + std::to_string(static_cast<long>(pid)) + ",\"exe\":\"" +
                        OsProcJsonEscape(resolvedExe) + "\",\"exeDigest\":\"" + std::to_string(exeDigest) +
                        "\",\"argv\":" + OsProcJsonArray(childArgvStrings) +
                        ",\"pty\":false,\"shell\":" + (opts.shell ? "true" : "false") +
                        ",\"group\":" + (opts.newProcessGroup ? "true" : "false") + "}";
  OsProcEmit(api, "process_spawn", details);
  if (opts.timeoutMs > 0) {
    // Background timeout supervision: kill the managed group when the
    // deadline expires; the handle wait reaps it. The alive flag prevents a
    // late timer from signaling a recycled pid after the child was reaped.
    int timeoutMs = opts.timeoutMs;
    std::weak_ptr<std::atomic<bool>> weakAlive = alive;
    std::thread([pid, pgid, timeoutMs, weakAlive]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
      auto state = weakAlive.lock();
      if (state == nullptr || !state->load(std::memory_order_acquire)) {
        return;
      }
      if (pgid > 0) {
        kill(static_cast<pid_t>(-pgid), SIGKILL);
      }
      kill(pid, SIGKILL);
    }).detach();
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
    return api->MakeVoid(api);
  }
  OsProcSetIntAttr(api, obj.value.ptrVal, "__childPid", static_cast<long>(pid));
  OsProcSetIntAttr(api, obj.value.ptrVal, "__pgid", pgid);
  OsProcSetIntAttr(api, obj.value.ptrVal, "__exitCode", -1);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "wait", strlen("wait")),
           NewFn(api, OsSpawnProcessWait, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "kill", strlen("kill")),
           NewFn(api, OsSpawnProcessKill, nullptr, -1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "pid", strlen("pid")),
           NewFn(api, OsSpawnProcessPid, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "close", strlen("close")),
           NewFn(api, OsSpawnProcessClose, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, OsSpawnProcessClose, nullptr, 0, nullptr), LANG_SET_PUT);
  return obj;
}
#else
static uint64_t OsWinProcTag(const char *name) {
  static const char tagSpace = 0;
  uint64_t h = reinterpret_cast<uint64_t>(&tagSpace);
  for (const char *p = name; *p != '\0'; ++p) {
    h ^= static_cast<uint64_t>(static_cast<unsigned char>(*p));
    h *= 0x100000001B3ULL;
  }
  return h;
}
static HANDLE OsWinProcGetHandle(LangModuleApi *api, void *obj, const char *name) {
  void *ptr = nullptr;
  if (api->object->Unwrap(api, LangSlotObject(obj), OsWinProcTag(name), &ptr) != LANG_OK) {
    return nullptr;
  }
  return static_cast<HANDLE>(ptr);
}
static void OsWinProcSetHandle(LangModuleApi *api, void *obj, const char *name, HANDLE h) {
  void *dropped = nullptr;
  api->object->RemoveWrap(api, LangSlotObject(obj), OsWinProcTag(name), &dropped);
  if (h == nullptr || h == INVALID_HANDLE_VALUE) {
    return;
  }
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = h;
  opts.tag = OsWinProcTag(name);
  api->object->Wrap(api, LangSlotObject(obj), &opts);
}
static long OsWinProcIntAttr(LangModuleApi *api, void *obj, const char *name, long def) {
  LangSlot v = api->Get(api, LangSlotObject(obj), api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
  return v.type == LANG_SLOT_INT ? static_cast<long>(v.value.intVal) : def;
}
static void OsWinProcSetIntAttr(LangModuleApi *api, void *obj, const char *name, long value) {
  api->Set(api, LangSlotObject(obj), api->MakeString(api, name, strlen(name)), api->MakeInt(api, value), LANG_SET_PUT);
}
static std::string OsWinProcQuoteArg(const std::string &arg) {
  bool needsQuote = arg.empty() || arg.find_first_of(" \t\"") != std::string::npos;
  if (!needsQuote) {
    return arg;
  }
  std::string out = "\"";
  size_t backslashes = 0;
  for (char c : arg) {
    if (c == '\\') {
      ++backslashes;
      continue;
    }
    if (c == '"') {
      out.append(backslashes * 2 + 1, '\\');
      out += '"';
    } else {
      out.append(backslashes, '\\');
      out += c;
    }
    backslashes = 0;
  }
  out.append(backslashes * 2, '\\');
  out += "\"";
  return out;
}
static std::string OsWinProcBuildCommandLine(const std::vector<std::string> &argv) {
  std::string out;
  for (size_t i = 0; i < argv.size(); ++i) {
    if (i > 0) {
      out += " ";
    }
    out += OsWinProcQuoteArg(argv[i]);
  }
  return out;
}
static std::string OsWinProcWideToUtf8(const std::wstring &w) {
  if (w.empty()) {
    return "";
  }
  int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) {
    return "";
  }
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
  return out;
}
// Puts `process` into a new job whose last handle closing kills every
// member, and returns the job handle (nullptr when the job could not be
// created: the caller then still holds the process handle).
HANDLE OsWinCreateKillOnCloseJob(HANDLE process) {
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job == nullptr) {
    return nullptr;
  }
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
  if (!AssignProcessToJobObject(job, process)) {
    CloseHandle(job);
    return nullptr;
  }
  return job;
}
// Keeps the job of an ungoverned shell command whose background processes
// outlive the command: the handle stays open for the rest of the run, so
// the processes live on under the job and the interpreter's exit reclaims
// them through the kill-on-close rule.
static void OsWinParkShellJob(HANDLE job) {
  static std::mutex parkMutex;
  static std::vector<HANDLE> parkedJobs;
  std::lock_guard<std::mutex> lock(parkMutex);
  parkedJobs.push_back(job);
}
static void OsWinProcEmitExit(LangModuleApi *api, long pid, long code, const char *source) {
  std::string details = "{\"pid\":" + std::to_string(pid) + ",\"exitCode\":" + std::to_string(code) + ",\"source\":\"" +
                        std::string(source) + "\"}";
  OsProcEmit(api, "process_exit", details.c_str());
}
static LangSlot OsSpawnProcessWaitWin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  long pid = OsWinProcIntAttr(api, obj, "__childPid", -1);
  if (pid <= 0) {
    return api->MakeInt(api, OsWinProcIntAttr(api, obj, "__exitCode", -1));
  }
  HANDLE proc = OsWinProcGetHandle(api, obj, "__hProc");
  if (proc == nullptr) {
    OsProcEmit(api, "process_reap_failed", "{\"pid\":" + std::to_string(pid) + ",\"reason\":\"no-handle\"}");
    return api->MakeInt(api, -1);
  }
  DWORD wr = WaitForSingleObject(proc, 2000);
  if (wr == WAIT_TIMEOUT) {
    HANDLE job = OsWinProcGetHandle(api, obj, "__hJob");
    if (job != nullptr) {
      TerminateJobObject(job, 1);
    }
    TerminateProcess(proc, 1);
    wr = WaitForSingleObject(proc, 2000);
  }
  if (wr != WAIT_OBJECT_0) {
    OsProcEmit(api, "process_reap_failed", "{\"pid\":" + std::to_string(pid) + ",\"errno\":\"timeout\"}");
    return api->MakeInt(api, -1);
  }
  DWORD code = 0;
  GetExitCodeProcess(proc, &code);
  long signedCode = static_cast<long>(code);
  OsWinProcSetIntAttr(api, obj, "__childPid", -1);
  OsWinProcSetIntAttr(api, obj, "__exitCode", signedCode);
  OsWinProcSetIntAttr(api, obj, "__exited", 1);
  OsProcMarkDead(pid, nullptr);
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, pid);
  }
  OsWinProcEmitExit(api, pid, signedCode, "wait");
  HANDLE job = OsWinProcGetHandle(api, obj, "__hJob");
  if (job != nullptr) {
    CloseHandle(job);
    OsWinProcSetHandle(api, obj, "__hJob", nullptr);
  }
  CloseHandle(proc);
  OsWinProcSetHandle(api, obj, "__hProc", nullptr);
  return api->MakeInt(api, signedCode);
}
static LangSlot OsSpawnProcessKillWin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  long pid = OsWinProcIntAttr(api, obj, "__childPid", -1);
  if (pid <= 0) {
    return api->MakeVoid(api);
  }
  HANDLE job = OsWinProcGetHandle(api, obj, "__hJob");
  if (job != nullptr) {
    TerminateJobObject(job, 1);
  }
  HANDLE proc = OsWinProcGetHandle(api, obj, "__hProc");
  if (proc != nullptr) {
    TerminateProcess(proc, 1);
  }
  OsProcEmit(api, "process_signal", "{\"pid\":" + std::to_string(pid) + ",\"signal\":9,\"group\":true}");
  return api->MakeVoid(api);
}
static LangSlot OsSpawnProcessPidWin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  return api->MakeInt(api, OsWinProcIntAttr(api, LangReceiverPtr(api), "__childPid", -1));
}
static LangSlot OsSpawnProcessCloseWin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  (void)args;
  (void)argc;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  long pid = OsWinProcIntAttr(api, obj, "__childPid", -1);
  if (pid > 0) {
    HANDLE job = OsWinProcGetHandle(api, obj, "__hJob");
    if (job != nullptr) {
      TerminateJobObject(job, 1);
    }
    HANDLE proc = OsWinProcGetHandle(api, obj, "__hProc");
    if (proc != nullptr) {
      TerminateProcess(proc, 1);
      WaitForSingleObject(proc, 2000);
      DWORD code = 0;
      GetExitCodeProcess(proc, &code);
      OsProcEmit(api, "process_signal", "{\"pid\":" + std::to_string(pid) + ",\"signal\":9,\"group\":true}");
      OsWinProcEmitExit(api, pid, static_cast<long>(code), "close");
      CloseHandle(proc);
      OsWinProcSetHandle(api, obj, "__hProc", nullptr);
      OsWinProcSetIntAttr(api, obj, "__childPid", -1);
      OsWinProcSetIntAttr(api, obj, "__exitCode", static_cast<long>(code));
      OsWinProcSetIntAttr(api, obj, "__exited", 1);
      OsProcMarkDead(pid, nullptr);
      const LangPolicyApi *vmApi = api->policy;
      if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
        vmApi->UnregisterManagedProcess(api, pid);
      }
    }
    if (job != nullptr) {
      CloseHandle(job);
      OsWinProcSetHandle(api, obj, "__hJob", nullptr);
    }
  }
  return api->MakeVoid(api);
}
LangSlot OsSpawnProcess(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc < 1 || args[0].type != LANG_SLOT_STRING || args[0].value.strVal == nullptr) {
    RaiseErr(api, "TypeError", "spawnProcess: executable must be a string");
    return api->MakeVoid(api);
  }
  std::string exe(args[0].value.strVal, args[0].strLen != 0 ? args[0].strLen : strlen(args[0].value.strVal));
  if (exe.find('\0') != std::string::npos) {
    OsRejectNul(api, "spawnProcess: executable");
    return api->MakeVoid(api);
  }
  std::vector<std::string> argv;
  if (argc >= 2 && args[1].type != LANG_SLOT_VOID) {
    if (!BuildSpawnArgv(api, &args[1], 1, argv, "spawnProcess", true)) {
      return api->MakeVoid(api);
    }
  }
  ProcessLaunchOptions opts;
  if (argc >= 3 && args[2].type != LANG_SLOT_VOID) {
    if (!ParseProcessOptions(api, args[2], &opts)) {
      return api->MakeVoid(api);
    }
    if (!opts.stderrFile.empty()) {
      // The shared option parser accepts the pty-only key; spawnProcess has
      // no stderr redirection, and silently dropping it would lose event
      // streams the caller believes are captured.
      RaiseErr(api, "TypeError", "spawnProcess does not support stderrFile (pty.spawn only)");
      return api->MakeVoid(api);
    }
  }
  if (argc > 3) {
    RaiseErr(api, "TypeError", "spawnProcess takes at most 3 arguments");
    return api->MakeVoid(api);
  }
  std::vector<std::string> childArgv;
  if (opts.shell) {
    std::string command = exe;
    for (const auto &a : argv) {
      command += " " + a;
    }
    childArgv = {"cmd.exe", "/c", command};
  } else {
    childArgv.push_back(exe);
    for (const auto &a : argv) {
      childArgv.push_back(a);
    }
  }
  std::string cmdline = OsWinProcBuildCommandLine(childArgv);
  std::wstring wcmd = U8ToWide(cmdline.c_str());
  std::wstring wcwd = opts.cwd.empty() ? std::wstring() : U8ToWide(opts.cwd.c_str());
  bool envRebuilt = false;
  std::vector<wchar_t> envBlock = OsWinBuildChildEnv(opts, api, &envRebuilt);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  // The environment block below is UTF-16: without CREATE_UNICODE_ENVIRONMENT
  // CreateProcess parses the wide bytes as ANSI entries and rejects the block
  // with ERROR_INVALID_PARAMETER (the spawn-env option was never exercised on
  // a Windows host before, so the missing flag stayed invisible).
  DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | (opts.newProcessGroup ? CREATE_NEW_PROCESS_GROUP : 0);
  BOOL ok = CreateProcessW(nullptr, const_cast<wchar_t *>(wcmd.c_str()), nullptr, nullptr, FALSE, flags,
                           envRebuilt ? envBlock.data() : nullptr, opts.cwd.empty() ? nullptr : wcwd.c_str(), &si, &pi);
  if (!ok) {
    RaiseErr(api, "OSError", "spawnProcess: CreateProcess failed");
    return api->MakeVoid(api);
  }
  HANDLE job = OsWinCreateKillOnCloseJob(pi.hProcess);
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  long pid = static_cast<long>(pi.dwProcessId);
  OsProcTrackAlive(pid);
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
    vmApi->RegisterManagedProcess(api, pid, 0);
  }
  std::string details = "{\"pid\":" + std::to_string(pid) + ",\"exe\":\"" + OsProcJsonEscape(exe) +
                        "\",\"pty\":false,\"shell\":" + (opts.shell ? "true" : "false") + "}";
  OsProcEmit(api, "process_spawn", details);
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    if (job != nullptr) {
      TerminateJobObject(job, 1);
    }
    TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    if (job != nullptr) {
      CloseHandle(job);
    }
    return api->MakeVoid(api);
  }
  OsWinProcSetHandle(api, obj.value.ptrVal, "__hProc", pi.hProcess);
  OsWinProcSetHandle(api, obj.value.ptrVal, "__hJob", job);
  OsWinProcSetIntAttr(api, obj.value.ptrVal, "__childPid", pid);
  OsWinProcSetIntAttr(api, obj.value.ptrVal, "__exitCode", -1);
  OsWinProcSetIntAttr(api, obj.value.ptrVal, "__exited", 0);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "wait", strlen("wait")),
           NewFn(api, OsSpawnProcessWaitWin, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "kill", strlen("kill")),
           NewFn(api, OsSpawnProcessKillWin, nullptr, -1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "pid", strlen("pid")),
           NewFn(api, OsSpawnProcessPidWin, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "close", strlen("close")),
           NewFn(api, OsSpawnProcessCloseWin, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, OsSpawnProcessCloseWin, nullptr, 0, nullptr), LANG_SET_PUT);
  if (opts.timeoutMs > 0) {
    HANDLE dupProc = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), pi.hProcess, GetCurrentProcess(), &dupProc, 0, FALSE,
                        DUPLICATE_SAME_ACCESS)) {
      int timeoutMs = opts.timeoutMs;
      // The timeout ends the whole process tree: the job goes first so a
      // descendant the child started dies with it, then the child itself.
      HANDLE dupJob = nullptr;
      if (job != nullptr &&
          !DuplicateHandle(GetCurrentProcess(), job, GetCurrentProcess(), &dupJob, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        dupJob = nullptr;
      }
      std::thread([dupProc, dupJob, timeoutMs]() {
        if (WaitForSingleObject(dupProc, static_cast<DWORD>(timeoutMs)) == WAIT_TIMEOUT) {
          if (dupJob != nullptr) {
            TerminateJobObject(dupJob, 1);
          }
          TerminateProcess(dupProc, 1);
        }
        CloseHandle(dupProc);
        if (dupJob != nullptr) {
          CloseHandle(dupJob);
        }
      }).detach();
    }
  }
  return obj;
}
#endif
bool BuildSpawnArgv(LangModuleApi *api, const LangSlot *args, int argc, std::vector<std::string> &argv,
                    const char *what, bool allowEmpty) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", (std::string(what) + ": argv must be an array of strings").c_str());
    return false;
  }
  struct ArgvCtx {
    std::vector<std::string> *argv;
    bool hasError;
    bool hasNul;
  } actx;
  actx.argv = &argv;
  actx.hasError = false;
  actx.hasNul = false;
  LangSlot iterSlot2 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey2{};
  iterKey2.type = LANG_SLOT_VOID;
  LangSlot iterVal2{};
  iterVal2.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot2, &iterKey2, &iterVal2)) {
    if ([](LangModuleApi *apiCb, LangSlot *elem, void *userCtx) -> int {
          auto *c = static_cast<ArgvCtx *>(userCtx);
          if (elem->type != LANG_SLOT_STRING) {
            c->hasError = true;
            return 1;
          }
          size_t len = elem->strLen != 0 ? elem->strLen : strlen(elem->value.strVal);
          if (elem->value.strVal != nullptr && memchr(elem->value.strVal, '\0', len) != nullptr) {
            // execve argv elements are C strings: an embedded NUL would truncate
            // the argument to its prefix and hand the child a different command
            // shape than the caller spelled.
            c->hasNul = true;
            return 1;
          }
          c->argv->push_back(std::string(elem->value.strVal));
          return 0;
        }(api, &iterVal2, &actx) != 0) {
      break;
    }
  };
  if (actx.hasNul) {
    OsRejectNul(api, (std::string(what) + ": argv element").c_str());
    return false;
  }
  if (actx.hasError || (!allowEmpty && argv.empty())) {
    RaiseErr(api, "TypeError", (std::string(what) + ": argv must be a non-empty array of strings").c_str());
    return false;
  }
  return true;
}
LangSlot OsSpawn(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
#ifdef _WIN32
  return OsSpawnWin(api, data, args, argc);
#else
  std::vector<std::string> argv;
  if (!BuildSpawnArgv(api, args, argc, argv, "spawn", false)) {
    return api->MakeVoid(api);
  }
  int inPipe[2];
  int outPipe[2];
  if (pipe(inPipe) != 0 || pipe(outPipe) != 0) {
    RaiseErr(api, "OSError", "spawn: pipe failed");
    return api->MakeVoid(api);
  }
  // All four ends carry close-on-exec: a later child (spawn/pty/system)
  // must not inherit the parent's held ends - an inherited write end keeps
  // this child's stdin open past closeStdin, EOF never arrives, and the
  // wait hangs to its timeout. dup2 in the forked child clears the flag on
  // the DUPLICATED fd, so the stdio wiring survives exec unchanged.
  fcntl(inPipe[0], F_SETFD, FD_CLOEXEC);
  fcntl(inPipe[1], F_SETFD, FD_CLOEXEC);
  fcntl(outPipe[0], F_SETFD, FD_CLOEXEC);
  fcntl(outPipe[1], F_SETFD, FD_CLOEXEC);
  // A dead child must not kill the runtime with SIGPIPE mid-write; the
  // write path reports EPIPE instead (socket's per-socket SO_NOSIGPIPE
  // does not cover plain pipes).
  signal(SIGPIPE, SIG_IGN);
  const rlim_t childFsLimit = ChildFsSizeLimit(api);
  pid_t childPid = fork();
  if (childPid == -1) {
    close(inPipe[0]);
    close(inPipe[1]);
    close(outPipe[0]);
    close(outPipe[1]);
    RaiseErr(api, "OSError", "spawn: fork failed");
    return api->MakeVoid(api);
  }
  if (childPid == 0) {
    // Child: own a process group so host teardown can reclaim the tree.
    setpgid(0, 0);
    dup2(inPipe[0], 0);
    dup2(outPipe[1], 1);
    close(inPipe[0]);
    close(inPipe[1]);
    close(outPipe[0]);
    close(outPipe[1]);
    std::vector<char *> childArgv;
    childArgv.reserve(argv.size() + 1);
    for (std::string &a : argv) {
      childArgv.push_back(const_cast<char *>(a.c_str()));
    }
    childArgv.push_back(nullptr);
    if (!ApplyChildFsSizeLimit(childFsLimit)) {
      _exit(126);
    }
    execvp(childArgv[0], childArgv.data());
    _exit(127);
  }
  setpgid(childPid, childPid);
  OsProcTrackAlive(static_cast<long>(childPid));
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
      vmApi->RegisterManagedProcess(api, static_cast<long>(childPid), static_cast<long>(childPid));
    }
  }
  {
    std::string details = "{\"pid\":" + std::to_string(static_cast<long>(childPid)) + ",\"exe\":\"" +
                          OsProcJsonEscape(argv[0]) + "\",\"argv\":" + OsProcJsonArray(argv) +
                          ",\"pty\":false,\"group\":true}";
    OsProcEmit(api, "process_spawn", details);
  }
  // Parent: keep the write end of stdin and the read end of stdout.
  close(inPipe[0]);
  close(outPipe[1]);
  int outFd = outPipe[0];
  int flags = fcntl(outFd, F_GETFL, 0);
  if (flags >= 0) {
    fcntl(outFd, F_SETFL, flags | O_NONBLOCK);
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    close(inPipe[1]);
    close(outFd);
    kill(childPid, SIGTERM);
    return api->MakeVoid(api);
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__stdinFd", strlen("__stdinFd")),
           api->MakeInt(api, static_cast<long>(inPipe[1])), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__stdoutFd", strlen("__stdoutFd")),
           api->MakeInt(api, static_cast<long>(outFd)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__childPid", strlen("__childPid")),
           api->MakeInt(api, static_cast<long>(childPid)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__exited", strlen("__exited")),
           api->MakeInt(api, 0), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__exitCode", strlen("__exitCode")),
           api->MakeInt(api, -1), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "write", strlen("write")),
           NewFn(api, OsSpawnWrite, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "writeBytes", strlen("writeBytes")),
           NewFn(api, OsSpawnWriteBytes, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "read", strlen("read")),
           NewFn(api, OsSpawnRead, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readBytes", strlen("readBytes")),
           NewFn(api, OsSpawnReadBytes, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "closeStdin", strlen("closeStdin")),
           NewFn(api, OsSpawnCloseStdin, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "exited", strlen("exited")),
           NewFn(api, OsSpawnExited, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "exitCode", strlen("exitCode")),
           NewFn(api, OsSpawnExitCode, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "wait", strlen("wait")),
           NewFn(api, OsSpawnWait, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "pid", strlen("pid")),
           NewFn(api, OsSpawnPid, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, OsSpawnFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  return obj;
#endif
}
#ifndef _WIN32
// Report a start-failure errno to the openUrl parent through the status pipe.
// Returns false when the report itself could not go out; the reporting child
// then exits with a distinct code so a lost report is not read as success.
static bool OsWriteStartErr(int fd, int err) {
  ssize_t wrote = 0;
  do {
    wrote = ::write(fd, &err, sizeof(err));
  } while (wrote < 0 && errno == EINTR);
  return wrote == static_cast<ssize_t>(sizeof(err));
}
#endif
// os.openUrl(url) - hand a URL to the platform's default handler. The URL is
// passed as one argv element (no shell), so URL characters cannot inject a
// command. The call starts the opener and returns; a failure of the opener
// itself afterwards is not observed. Failing to start the opener (missing
// executable, permission denied) surfaces synchronously as OSError.
LangSlot OsOpenUrl(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "openUrl requires (url: str)");
    return api->MakeVoid(api);
  }
  std::string url(args[0].value.strVal, LangSlotStrLen(&args[0]));
  if (url.empty()) {
    RaiseErr(api, "ValueError", "openUrl: url must not be empty");
    return api->MakeVoid(api);
  }
  for (unsigned char c : url) {
    if (c < 0x20 || c == 0x7f) {
      RaiseErr(api, "ValueError", "openUrl: url must not contain control characters");
      return api->MakeVoid(api);
    }
  }
#ifdef _WIN32
  return OsOpenUrlWin(api, data, args, argc);
#else
#ifdef __APPLE__
  const char *opener = "open";
#else
  const char *opener = "xdg-open";
#endif
  // Double fork with a close-on-exec status pipe. The grandchild execs the
  // opener and is re-parented to init, so no zombie accumulates in this
  // process; the pipe stays open across both exits and closes on a successful
  // exec, so a synchronously readable errno means the opener did not start.
  int fds[2];
  if (::pipe(fds) != 0) {
    RaiseErr(api, "OSError", "openUrl: failed to create the status pipe");
    return api->MakeVoid(api);
  }
  ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
  pid_t middle = ::fork();
  if (middle < 0) {
    ::close(fds[0]);
    ::close(fds[1]);
    RaiseErr(api, "OSError", "openUrl: failed to start the URL opener");
    return api->MakeVoid(api);
  }
  if (middle == 0) {
    ::close(fds[0]);
    pid_t leaf = ::fork();
    if (leaf < 0) {
      int forkErr = errno;
      ::_exit(OsWriteStartErr(fds[1], forkErr) ? 127 : 126);
    }
    if (leaf > 0) {
      ::_exit(0);  // The grandchild is re-parented to init.
    }
    // The handler must not write into the caller's terminal: detach stdio
    // before exec so a chatty opener cannot corrupt a full-screen UI.
    int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, STDIN_FILENO);
      ::dup2(devnull, STDOUT_FILENO);
      ::dup2(devnull, STDERR_FILENO);
      ::close(devnull);
    }
    char *openerArgv[3] = {const_cast<char *>(opener), const_cast<char *>(url.c_str()), nullptr};
    ::execvp(opener, openerArgv);
    int execErr = errno;
    ::_exit(OsWriteStartErr(fds[1], execErr) ? 127 : 126);
  }
  ::close(fds[1]);
  int status = 0;
  while (::waitpid(middle, &status, 0) < 0) {
    if (errno != EINTR) {
      ::close(fds[0]);
      RaiseErr(api, "OSError", "openUrl: failed to reap the URL opener launcher");
      return api->MakeVoid(api);
    }
  }
  int startErr = 0;
  ssize_t got = 0;
  do {
    got = ::read(fds[0], &startErr, sizeof(startErr));
  } while (got < 0 && errno == EINTR);
  ::close(fds[0]);
  if (got == static_cast<ssize_t>(sizeof(startErr))) {
    std::string msg = std::string("openUrl: cannot start the URL opener '") + opener + "': " + ::strerror(startErr);
    RaiseErr(api, "OSError", msg.c_str());
  } else if (got == 0 && !(WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
    // The launcher fork failed and its errno report did not come through; a
    // launcher exit other than a clean 0 with an empty pipe is still a failed
    // start.
    RaiseErr(api, "OSError", "openUrl: failed to start the URL opener");
  }
  return api->MakeVoid(api);
#endif
}
