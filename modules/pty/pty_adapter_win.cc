#include "posix_compat.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include "pty_adapter.h"
#include "pty_context.h"
#include "pty_util.h"
#include "da1_handshake.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"
#include "process_options.h"
#include "json_escape.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
// The error helpers and the object slot borrow come from pty_util.h.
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
static void PtyEmitEventWin(LangModuleApi *api, const char *type, const std::string &details) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->EmitEvent != nullptr) {
    vmApi->EmitEvent(api, type, details.c_str());
  }
}
static std::string WinProcWideToUtf8(const std::wstring &w) {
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
using lang::common::U8ToWide;
static LangSlot PtyFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc);
static const int kPtyBufSize = 65536;
static const int kDefaultRows = 24;
static const int kDefaultCols = 80;
// Free a PtyAsyncContext (resultStr + errorMsg + struct). Shared by the
// resume path and the park release callback so
// VM shutdown can free contexts from coroutines abandoned in CORO_WAITING.
static void PtyAsyncContextFree(PtyAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  free(ctx->resultStr);
  free(ctx->errorMsg);
  free(ctx);
}
// Park release callback (LangParkOpts::cleanup). VM shutdown invokes this
// for HeapFrames abandoned in CORO_WAITING state, freeing the
// PtyAsyncContext that would otherwise leak at process exit.
static void PtyCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  PtyAsyncContextFree(static_cast<PtyAsyncContext *>(info->ctx));
}
// Tag for a handle binding: the module-unique static's address mixed with an
// FNV-1a of the attribute name, so each name keys its own binding and no
// other module's Unwrap can match.
static uint64_t HandleAttrTag(const char *name) {
  static const char tagSpace = 0;
  uint64_t h = reinterpret_cast<uint64_t>(&tagSpace);
  for (const char *p = name; *p != '\0'; ++p) {
    h ^= static_cast<uint64_t>(static_cast<unsigned char>(*p));
    h *= 0x100000001B3ULL;
  }
  return h;
}
static HANDLE GetHandleAttr(LangModuleApi *api, void *obj, const char *name) {
  void *ptr = nullptr;
  if (api->object->Unwrap(api, LangSlotObject(obj), HandleAttrTag(name), &ptr) != LANG_OK) {
    return nullptr;
  }
  return static_cast<HANDLE>(ptr);
}
static void SetHandleAttr(LangModuleApi *api, void *obj, const char *name, HANDLE h) {
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = h;
  opts.tag = HandleAttrTag(name);
  void *dropped = nullptr;
  // Set semantics: a re-registration under the same name replaces the
  // previous binding.
  api->object->RemoveWrap(api, LangSlotObject(obj), opts.tag, &dropped);
  api->object->Wrap(api, LangSlotObject(obj), &opts);
}
static long GetChildPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), LANG_READ_HAND_OUT);
  if (pidSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<long>(pidSlot.value.intVal);
}
// Build a Windows command line from argv, quoting arguments that need it.
// Backslashes must be doubled before a '"' (odd count escapes it) and before
// the closing quote, per CommandLineToArgvW parsing rules; otherwise an arg
// ending in '\' (e.g. a directory path) would be silently corrupted.
static std::string QuoteArg(const std::string &arg) {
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
static std::string BuildCommandLine(const std::vector<std::string> &argv) {
  std::string cmdline;
  for (size_t i = 0; i < argv.size(); ++i) {
    if (i > 0) {
      cmdline += " ";
    }
    cmdline += QuoteArg(argv[i]);
  }
  return cmdline;
}
// Terminate the child: Ctrl+C through the console input, ~2s grace, then
// TerminateProcess. Marks the child as reaped.
static void TerminateChild(LangModuleApi *api, void *obj) {
  long childPid = GetChildPid(api, obj);
  if (childPid < 0) {
    return;
  }
  HANDLE hProcess = GetHandleAttr(api, obj, "__hProcess");
  if (hProcess == nullptr) {
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    return;
  }
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");
  if (inWrite != nullptr) {
    char ctrlC = '\x03';
    DWORD written = 0;
    WriteFile(inWrite, &ctrlC, 1, &written, nullptr);
  }
  HANDLE job = GetHandleAttr(api, obj, "__hJob");
  if (job != nullptr) {
    TerminateJobObject(job, 1);
  }
  DWORD r = WaitForSingleObject(hProcess, 2000);
  if (r != WAIT_OBJECT_0) {
    TerminateProcess(hProcess, 1);
    WaitForSingleObject(hProcess, 1000);
  }
  DWORD code = 0;
  bool reaped = WaitForSingleObject(hProcess, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(hProcess, &code);
  PtyEmitEventWin(api, "process_signal", "{\"pid\":" + std::to_string(childPid) + ",\"signal\":9,\"pty\":true}");
  if (reaped) {
    PtyEmitEventWin(api, "process_exit",
                    "{\"pid\":" + std::to_string(childPid) +
                      ",\"exitCode\":" + std::to_string(static_cast<long>(code)) + ",\"source\":\"terminate\"}");
  } else {
    PtyEmitEventWin(api, "process_reap_failed", "{\"pid\":" + std::to_string(childPid) + "}");
  }
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
      vmApi->UnregisterManagedProcess(api, childPid);
    }
  }
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
           LANG_SET_PUT);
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
    // silent default), and the effective pair must fit the console window.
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
  std::vector<std::string> argv;
  if (BuildArgvFromList(api, &args[0], argv) != 0) {
    RaiseErr(api, "TypeError", "pty.spawn: argv must be a non-empty array of strings");
    return api->MakeVoid(api);
  }
  if (opts.shell) {
    std::string command;
    for (size_t i = 0; i < argv.size(); ++i) {
      if (i > 0) {
        command += " ";
      }
      command += QuoteArg(argv[i]);
    }
    argv.clear();
    argv.push_back("cmd.exe");
    argv.push_back("/c");
    argv.push_back(command);
  }
  std::string cmdline = BuildCommandLine(argv);
  // stderr redirection: with stderrFile the child's standard error handle
  // opens the file (create if missing, append) while stdin/stdout stay wired
  // to the pseudo console. The parent opens the file so an unusable path
  // fails the spawn with a typed error instead of an opaque child exit.
  HANDLE stderrHandle = nullptr;
  if (!opts.stderrFile.empty()) {
    if (api->policy != nullptr && api->policy->EnforceCapability != nullptr) {
      // A governed run must hold the fs.write grant for the redirection
      // target: the child writes there outside the script's own file calls,
      // so the call-boundary gate cannot judge it.
      api->policy->EnforceCapability(api, "fs.write", opts.stderrFile.c_str());
    }
    SECURITY_ATTRIBUTES inheritSa;
    inheritSa.nLength = sizeof(inheritSa);
    inheritSa.bInheritHandle = TRUE;
    inheritSa.lpSecurityDescriptor = nullptr;
    stderrHandle =
      CreateFileW(U8ToWide(opts.stderrFile.c_str()).c_str(), FILE_APPEND_DATA | SYNCHRONIZE,
                  FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritSa, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (stderrHandle == INVALID_HANDLE_VALUE) {
      DWORD err = GetLastError();
      const char *typeName = "OSError";
      if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
        typeName = "FileNotFoundError";
      } else if (err == ERROR_ACCESS_DENIED) {
        typeName = "PermissionError";
      }
      LangSlot errnoVal = api->MakeInt(api, static_cast<long long>(err));
      const char *names[] = {"errno"};
      LangSlot vals[] = {errnoVal};
      RaiseErrEx(api, typeName, "pty.spawn: cannot open stderr file", names, vals, 1);
      return api->MakeVoid(api);
    }
  }
  HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
  HPCON hpc = nullptr;
  STARTUPINFOEXW si;
  PROCESS_INFORMATION pi;
  memset(&si, 0, sizeof(si));
  memset(&pi, 0, sizeof(pi));
  SECURITY_ATTRIBUTES sa;
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  sa.lpSecurityDescriptor = nullptr;
  if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0)) {
    if (stderrHandle != nullptr) {
      CloseHandle(stderrHandle);
    }
    RaiseErr(api, "RuntimeError", "pty.spawn: CreatePipe failed");
    return api->MakeVoid(api);
  }
  if (!SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0) ||
      !SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    if (stderrHandle != nullptr) {
      CloseHandle(stderrHandle);
    }
    RaiseErr(api, "RuntimeError", "pty.spawn: SetHandleInformation failed");
    return api->MakeVoid(api);
  }
  COORD size;
  size.X = static_cast<SHORT>(cols);
  size.Y = static_cast<SHORT>(rows);
  HRESULT hr = CreatePseudoConsole(size, inRead, outWrite, 0, &hpc);
  if (FAILED(hr)) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    ClosePseudoConsole(hpc);
    if (stderrHandle != nullptr) {
      CloseHandle(stderrHandle);
    }
    RaiseErr(api, "RuntimeError", "pty.spawn: CreatePseudoConsole failed");
    return api->MakeVoid(api);
  }
  // Attach the child to the pseudo console via the thread attribute list and
  // let the system set up the child's standard handles (a pseudo-console
  // input/output pair). This mirrors Windows Terminal's
  // ConptyConnection::_LaunchAttachedClient: STARTF_USESTDHANDLES is set but
  // hStdInput/hStdOutput/hStdError stay NULL (zero-initialized), so the
  // pseudo-console attachment wires the child's console handles. Do NOT pass
  // the ConPTY pipes as the child's std handles: the child's stdin then becomes
  // a raw pipe that console reads (GetConsoleMode / cmd.exe input) fail on, so
  // interactive input never reaches the child. With stderrFile, hStdError is
  // the (inheritable) file handle instead of NULL; the pseudo-console
  // attachment wires the remaining NULL std handles and the handle list
  // restricts inheritance to exactly that file.
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  if (stderrHandle != nullptr) {
    si.StartupInfo.hStdError = stderrHandle;
  }
  SIZE_T sz = 0;
  InitializeProcThreadAttributeList(nullptr, stderrHandle != nullptr ? 2 : 1, 0, &sz);
  si.lpAttributeList = static_cast<PPROC_THREAD_ATTRIBUTE_LIST>(malloc(sz));
  if (si.lpAttributeList == nullptr ||
      !InitializeProcThreadAttributeList(si.lpAttributeList, stderrHandle != nullptr ? 2 : 1, 0, &sz)) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    ClosePseudoConsole(hpc);
    if (stderrHandle != nullptr) {
      CloseHandle(stderrHandle);
    }
    RaiseErr(api, "RuntimeError", "pty.spawn: InitializeProcThreadAttributeList failed");
    return api->MakeVoid(api);
  }
  if (!UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc, sizeof(hpc), nullptr,
                                 nullptr)) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    ClosePseudoConsole(hpc);
    if (stderrHandle != nullptr) {
      CloseHandle(stderrHandle);
    }
    RaiseErr(api, "RuntimeError", "pty.spawn: UpdateProcThreadAttribute failed");
    return api->MakeVoid(api);
  }
  HANDLE inheritList[1];
  if (stderrHandle != nullptr) {
    inheritList[0] = stderrHandle;
    if (!UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inheritList,
                                   sizeof(inheritList), nullptr, nullptr)) {
      CloseHandle(inRead);
      CloseHandle(inWrite);
      CloseHandle(outRead);
      CloseHandle(outWrite);
      DeleteProcThreadAttributeList(si.lpAttributeList);
      free(si.lpAttributeList);
      ClosePseudoConsole(hpc);
      CloseHandle(stderrHandle);
      RaiseErr(api, "RuntimeError", "pty.spawn: UpdateProcThreadAttribute(handle list) failed");
      return api->MakeVoid(api);
    }
  }
  // A governed run hands a child only the host variables it may read.
  const std::function<bool(const std::string &)> inheritFilter = MakeEnvInheritFilter(api);
  bool envFiltered = false;
  std::vector<std::wstring> envEntries;
  if (!opts.clearEnv) {
    LPWCH block = GetEnvironmentStringsW();
    if (block != nullptr) {
      for (const wchar_t *p = block; *p != L'\0'; p += wcslen(p) + 1) {
        std::wstring entry(p);
        if (!entry.empty() && entry[0] == L'=') {
          continue;
        }
        size_t eq = entry.find(L'=');
        std::string name = WinProcWideToUtf8(eq == std::wstring::npos ? entry : entry.substr(0, eq));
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
          envFiltered = true;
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
  std::sort(envEntries.begin(), envEntries.end());
  std::vector<wchar_t> envBlock;
  for (const auto &entry : envEntries) {
    envBlock.insert(envBlock.end(), entry.begin(), entry.end());
    envBlock.push_back(L'\0');
  }
  if (envBlock.empty()) {
    envBlock.push_back(L'\0');
  }
  envBlock.push_back(L'\0');
  std::wstring wcmdline = U8ToWide(cmdline.c_str());
  std::wstring wcwd;
  if (!opts.cwd.empty()) {
    wcwd = U8ToWide(opts.cwd.c_str());
    // CreateProcessW's current-directory parameter rejects the forward-slash
    // spelling a caller may have carried over from a canonicalized path.
    for (wchar_t &ch : wcwd) {
      if (ch == L'/') {
        ch = L'\\';
      }
    }
  }
  // The block is built as Unicode, so CreateProcessW must be told to parse
  // lpEnvironment as wide characters: without CREATE_UNICODE_ENVIRONMENT the
  // system reads the wide bytes as an ANSI block, splits them into nameless
  // entries and fails the spawn with ERROR_INVALID_PARAMETER (87) for every
  // non-empty block.
  DWORD creationFlags = EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
  if (opts.newProcessGroup) {
    creationFlags |= CREATE_NEW_PROCESS_GROUP;
  }
  BOOL ok = CreateProcessW(nullptr, const_cast<wchar_t *>(wcmdline.c_str()), nullptr, nullptr,
                           stderrHandle != nullptr ? TRUE : FALSE, creationFlags,
                           (opts.clearEnv || !opts.env.empty() || envFiltered) ? envBlock.data() : nullptr,
                           opts.cwd.empty() ? nullptr : wcwd.c_str(), &si.StartupInfo, &pi);
  if (!ok) {
    // Capture the spawn error before the handle cleanup overwrites it: the
    // code is the only discriminator between a rejected environment block,
    // a bad path and a denied executable.
    const DWORD spawnError = GetLastError();
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    ClosePseudoConsole(hpc);
    if (stderrHandle != nullptr) {
      CloseHandle(stderrHandle);
    }
    RaiseErr(api, "RuntimeError",
             ("pty.spawn: CreateProcess failed (error " + std::to_string(spawnError) + ")").c_str());
    return api->MakeVoid(api);
  }
  if (stderrHandle != nullptr) {
    // The child holds its own copy of the handle; this side can close it.
    CloseHandle(stderrHandle);
    stderrHandle = nullptr;
  }
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job != nullptr) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, pi.hProcess);
  }
  ResumeThread(pi.hThread);
  CloseHandle(inRead);
  CloseHandle(outWrite);
  CloseHandle(pi.hThread);
  DeleteProcThreadAttributeList(si.lpAttributeList);
  free(si.lpAttributeList);
  // DA1 handshake (query-driven only). Conhost builds differ: some emit the
  // DA1 query (ESC[c) into the output stream at first client attach, some
  // never emit it. The read path answers a query at most once per pty
  // (Da1OnOutputChunk); an unanswered pty is correct on the never-query
  // builds - their input path opens on client attach, and any response they
  // did not ask for passes through into the child's console input buffer as
  // raw bytes (the ESC[?6c pollution that shadowed injected keys). The blind
  // startup burst this module used to write is gone for exactly that reason:
  // it cannot know whether a write lands before or after the parser arms,
  // and every post-arm write is child-visible pollution.
  {
    HANDLE pipeDup = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), inWrite, GetCurrentProcess(), &pipeDup, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
      Da1Register(inWrite, pipeDup);
    }
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    ClosePseudoConsole(hpc);
    return api->MakeVoid(api);
  }
  SetHandleAttr(api, obj.value.ptrVal, "__hpc", hpc);
  SetHandleAttr(api, obj.value.ptrVal, "__inWrite", inWrite);
  SetHandleAttr(api, obj.value.ptrVal, "__outRead", outRead);
  SetHandleAttr(api, obj.value.ptrVal, "__hProcess", pi.hProcess);
  SetHandleAttr(api, obj.value.ptrVal, "__hJob", job);
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
      vmApi->RegisterManagedProcess(api, static_cast<long>(pi.dwProcessId), 0);
    }
    std::string details = "{\"pid\":" + std::to_string(static_cast<long>(pi.dwProcessId)) + ",\"exe\":\"" +
                          ModuleJsonEscape(WinProcWideToUtf8(U8ToWide(argv[0].c_str()))) +
                          "\",\"pty\":true,\"group\":true}";
    PtyEmitEventWin(api, "process_spawn", details);
  }
  if (opts.timeoutMs > 0) {
    HANDLE dupProc = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), pi.hProcess, GetCurrentProcess(), &dupProc, 0, FALSE,
                        DUPLICATE_SAME_ACCESS)) {
      int timeoutMs = opts.timeoutMs;
      std::thread([dupProc, timeoutMs]() {
        if (WaitForSingleObject(dupProc, static_cast<DWORD>(timeoutMs)) == WAIT_TIMEOUT) {
          TerminateProcess(dupProc, 1);
        }
        CloseHandle(dupProc);
      }).detach();
    }
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__childPid", strlen("__childPid")),
           api->MakeInt(api, static_cast<long>(pi.dwProcessId)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__rows", strlen("__rows")),
           api->MakeInt(api, rows), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__cols", strlen("__cols")),
           api->MakeInt(api, cols), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "write", strlen("write")),
           NewFn(api, PtyWrite, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "read", strlen("read")),
           NewFn(api, PtyRead, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readBytes", strlen("readBytes")),
           NewFn(api, PtyReadBytes, nullptr, -1, nullptr), LANG_SET_PUT);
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
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, PtyFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  return obj;
}
// ========== PtyWrite ==========
LangSlot PtyWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");
  if (inWrite == nullptr) {
    RaiseErr(api, "RuntimeError", "pty.write: PTY is not open");
    return api->MakeVoid(api);
  }
  // Same payload contract as the POSIX arm: str or bytes (a terminal can
  // carry escape sequences with NUL bytes that the text view cannot).
  if (argc < 1 || (args[0].type != LANG_SLOT_STRING && args[0].type != LANG_SLOT_BYTES)) {
    RaiseErr(api, "RuntimeError", "pty.write: argument must be str or bytes");
    return api->MakeVoid(api);
  }
  const char *payload = nullptr;
  size_t len = 0;
  if (args[0].type == LANG_SLOT_STRING) {
    payload = args[0].value.strVal;
    len = LangSlotStrLen(&args[0]);
  } else {
    auto *buf = static_cast<LangBytesBuffer *>(args[0].value.ptrVal);
    payload = buf != nullptr ? buf->data : nullptr;
    len = buf != nullptr ? static_cast<size_t>(buf->len) : 0;
  }
  if (len == 0) {
    return api->MakeInt(api, 0);
  }
  // The swallow window is broader than DA1: any sustained child output can
  // drop input bytes before they ever become console input records (measured
  // ~25% loss per injected key against a 50fps repaint storm, reproducible
  // with a zero-ALang native child - control under tests/pty/conpty_drop/,
  // guard tests/pty/test_pty_conpty_repaint_key_delivery.al).
  // Buffering a frame into a single output write narrows the window ~6x but
  // cannot close it; there is no in-process detection or recovery (the write
  // always reports success, no ACK channel exists). Downstream TUI harnesses
  // that need lossless injection must apply an application-level ack+retry.
  size_t total = 0;
  while (total < len) {
    DWORD written = 0;
    if (!WriteFile(inWrite, payload + total, static_cast<DWORD>(len - total), &written, nullptr) || written == 0) {
      RaiseErr(api, "RuntimeError", "pty.write: write failed");
      return api->MakeInt(api, 0);
    }
    total += written;
  }
  return api->MakeInt(api, static_cast<long>(total));
}
// ========== PtyRead ==========
// Read from a pipe. Returns bytes read (>0), 0 on timeout with no data,
// or -1 on EOF (all write handles closed).
// WaitForSingleObject on an anonymous pipe read handle can return
// WAIT_OBJECT_0 spuriously when the pipe is empty; ReadFile would then block
// forever, so verify data availability with PeekNamedPipe and loop until the
// timeout elapses.
static int PtyReadPipe(HANDLE pipe, char *buf, int bufSize, DWORD waitMs) {
  DWORD start = GetTickCount();
  for (;;) {
    DWORD remaining = INFINITE;
    if (waitMs != INFINITE) {
      DWORD elapsed = GetTickCount() - start;
      if (elapsed >= waitMs) {
        return 0;
      }
      remaining = waitMs - elapsed;
    }
    DWORD r = WaitForSingleObject(pipe, remaining);
    if (r == WAIT_TIMEOUT) {
      return 0;
    }
    if (r != WAIT_OBJECT_0) {
      return 0;
    }
    DWORD avail = 0, total = 0, left = 0;
    if (PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, &total)) {
      if (avail > 0) {
        DWORD n = 0;
        if (ReadFile(pipe, buf, static_cast<DWORD>(bufSize), &n, nullptr) && n > 0) {
          return static_cast<int>(n);
        }
        return 0;
      }
      // No data but the pipe is still open (spurious wake) — keep waiting.
      continue;
    }
    DWORD err = GetLastError();
    if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED || err == ERROR_NO_DATA) {
      return -1;  // EOF
    }
    return 0;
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

// Pipe read paced by the VM clock: under a host-driven virtual clock the
// read polls in short slices until data arrives or the virtual deadline
// passes; otherwise it is the real-time read.
static int PtyReadPipeTimed(LangModuleApi *api, HANDLE pipe, char *buf, int bufSize, int timeoutMs) {
  const int64_t deadlineNs = PtyVirtualDeadlineNs(api, timeoutMs);
  if (deadlineNs == 0) {
    return PtyReadPipe(pipe, buf, bufSize, (timeoutMs < 0) ? INFINITE : static_cast<DWORD>(timeoutMs));
  }
  for (;;) {
    const int n = PtyReadPipe(pipe, buf, bufSize, 10);
    if (n != 0 || PtyVirtualDeadlinePassed(api, deadlineNs)) {
      return n;
    }
  }
}

LangSlot PtyRead(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    if (ctx->errorMsg != nullptr) {
      // Throw paths bypass the call-end sweep: free the context (and its
      // malloc'd message) before throwing -- copy into a std::string and
      // convert only at the throw boundary.
      std::string msg(ctx->errorMsg);
      PtyAsyncContextFree(ctx);
      RaiseErr(api, "RuntimeError", msg.c_str());
      return api->MakeString(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      // Shared string assembly: pending carry-over + NUL contract + lenient
      // decode (a ConPTY frame boundary can split a UTF-8 sequence).
      result = PtyMakeReadString(api, LangReceiverPtr(api), ctx->resultStr, strlen(ctx->resultStr));
    } else {
      result = api->MakeString(api, "", 0);
    }
    PtyAsyncContextFree(ctx);
    return result;
  }
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  HANDLE outRead = GetHandleAttr(api, obj, "__outRead");
  if (outRead == nullptr) {
    RaiseErr(api, "RuntimeError", "pty.read: PTY is not open");
    return api->MakeString(api, "", 0);
  }
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");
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
    char buf[kPtyBufSize];
    int n = PtyReadPipeTimed(api, outRead, buf, sizeof(buf) - 1, timeoutMs);
    if (n > 0) {
      // Deterministic DA1 handshake: if this chunk carries the query,
      // answer it now (also stops the startup fallback burst).
      Da1OnOutputChunk(inWrite, buf, n);
      return PtyMakeReadString(api, LangReceiverPtr(api), buf, static_cast<size_t>(n));
    }
    return api->MakeString(api, "", 0);
  }
  CoroCompletionHub::Instance().Initialize(api);
  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    RaiseErr(api, "RuntimeError", "pty.read: allocation failed");
    return api->MakeString(api, "", 0);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutMs = timeoutMs;
  ctx->readHandle = outRead;
  ctx->da1Key = inWrite;
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        int n = PtyReadPipeTimed(static_cast<LangModuleApi *>(pc->langApi), pc->readHandle, buf, sizeof(buf) - 1,
                                 pc->timeoutMs);
        if (n > 0) {
          // Deterministic DA1 handshake: if this chunk carries the query,
          // answer it now (also stops the startup fallback burst).
          Da1OnOutputChunk(pc->da1Key, buf, n);
          buf[n] = '\0';
          pc->resultStr = strdup(buf);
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
// ========== PtyReadBytes (bytes-returning read; mirrors the POSIX arm) ==========
LangSlot PtyReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: hand the result bytes to the VM (MakeBytes transfers on return;
  // no decode step -- the raw chunk is the contract).
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    LangSlot result;
    if (ctx->errorMsg != nullptr) {
      // Throw paths bypass the call-end sweep: free the context (and its
      // malloc'd message) before throwing -- copy into a std::string and
      // convert only at the throw boundary.
      std::string msg(ctx->errorMsg);
      PtyAsyncContextFree(ctx);
      RaiseErr(api, "OSError", msg.c_str());
      return api->MakeBytes(api, "", 0);
    }
    if (ctx->resultStr != nullptr && ctx->resultStrLen > 0) {
      result = PtyMakeReadBytes(api, LangReceiverPtr(api), ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    PtyAsyncContextFree(ctx);
    return result;
  }
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  HANDLE outRead = GetHandleAttr(api, obj, "__outRead");
  if (outRead == nullptr) {
    RaiseErr(api, "OSError", "pty.readBytes: PTY is not open");
    return api->MakeBytes(api, "", 0);
  }
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");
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
  if (api->coro->Frame(api) == nullptr) {
    // Direct (non-coroutine) context: blocking poll+read on the caller thread.
    char buf[kPtyBufSize];
    int n = PtyReadPipeTimed(api, outRead, buf, sizeof(buf), timeoutMs);
    if (n > 0) {
      // Deterministic DA1 handshake: if this chunk carries the query, answer
      // it now (parity with pty.read).
      Da1OnOutputChunk(inWrite, buf, n);
      return PtyMakeReadBytes(api, LangReceiverPtr(api), buf, static_cast<size_t>(n));
    }
    return api->MakeBytes(api, "", 0);
  }
  // Coroutine context: dispatch the blocking read to the worker pool so the
  // event loop is not starved (parity with pty.read).
  CoroCompletionHub::Instance().Initialize(api);
  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    RaiseErr(api, "OSError", "pty.readBytes: allocation failed");
    return api->MakeBytes(api, "", 0);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutMs = timeoutMs;
  ctx->readHandle = outRead;
  ctx->da1Key = inWrite;
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        int n =
          PtyReadPipeTimed(static_cast<LangModuleApi *>(pc->langApi), pc->readHandle, buf, sizeof(buf), pc->timeoutMs);
        if (n > 0) {
          // Deterministic DA1 handshake: if this chunk carries the query,
          // answer it now (parity with pty.read).
          Da1OnOutputChunk(pc->da1Key, buf, n);
          // Length-aware copy: unlike pty.read (strdup, string contract),
          // readBytes must preserve embedded NUL bytes.
          pc->resultStr = static_cast<char *>(malloc(static_cast<size_t>(n)));
          if (pc->resultStr != nullptr) {
            memcpy(pc->resultStr, buf, static_cast<size_t>(n));
            pc->resultStrLen = n;
          }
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
  return api->MakeBytes(api, "", 0);
}
// ========== PtyPoll ==========
// Returns true when the child process is still alive, false when it has
// exited or has already been reaped by wait().
LangSlot PtyPoll(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  if (GetChildPid(api, obj) < 0) {
    return api->MakeBool(api, 0);  // already reaped
  }
  HANDLE hProcess = GetHandleAttr(api, obj, "__hProcess");
  if (hProcess == nullptr) {
    return api->MakeBool(api, 0);
  }
  DWORD r = WaitForSingleObject(hProcess, 0);
  // WAIT_OBJECT_0 means the process has exited; anything else (WAIT_TIMEOUT)
  // means it is still running.
  return api->MakeBool(api, r != WAIT_OBJECT_0);
}
// ========== PtyPid ==========
LangSlot PtyPid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  return api->MakeInt(api, GetChildPid(api, obj));
}
// ========== PtyWait ==========
// Bounded wait core (worker shape): drain the ConPTY output pipe while
// probing the process, so a child blocked writing to a full pipe can exit
// (the POSIX wait drains its master for the same reason); escalate to
// TerminateProcess past the window; leave the child-pid attribute intact
// when even the termination cannot land (the handle keeps its disposal
// ability instead of the abandon shape that made kill/close no-ops).
// waitState 1 = reaped (resultInt carries the exit code), 0 = alive after
// escalation. Drained output rides ctx->drainedOutput for the resume.
// Monotonic wall offset for the bounded wait windows (the event loop's
// GetNowMs lives behind a different TU; this file carries its own).
static uint64_t PtyNowMsWin(void) {
  static LARGE_INTEGER freq = {0};
  if (freq.QuadPart == 0) {
    QueryPerformanceFrequency(&freq);
  }
  LARGE_INTEGER cnt;
  QueryPerformanceCounter(&cnt);
  return (uint64_t)(cnt.QuadPart * 1000ULL / freq.QuadPart);
}
static void PtyWaitWorkerWin(PtyAsyncContext *ctx) {
  HANDLE hProcess = static_cast<HANDLE>(ctx->winProcessHandle);
  HANDLE outRead = static_cast<HANDLE>(ctx->readHandle);
  std::string drained;
  double deadline = static_cast<double>(PtyNowMsWin()) + 15000.0;
  for (;;) {
    DWORD wr = WaitForSingleObject(hProcess, 50);
    if (wr == WAIT_OBJECT_0) {
      break;
    }
    // Drain whatever the child pushed out during the window (discard into
    // the drained buffer for later reads, same contract as the POSIX arm).
    DWORD avail = 0;
    if (PeekNamedPipe(outRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
      char buf[4096];
      DWORD n = 0;
      while (PeekNamedPipe(outRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
        if (!ReadFile(outRead, buf, sizeof(buf), &n, nullptr) || n == 0) {
          break;
        }
        drained.append(buf, static_cast<size_t>(n));
      }
    }
    if (static_cast<double>(PtyNowMsWin()) >= deadline) {
      break;
    }
  }
  if (WaitForSingleObject(hProcess, 0) == WAIT_OBJECT_0) {
    // Exited during the drain window: capture the exit code.
    DWORD code = 0;
    if (GetExitCodeProcess(hProcess, &code)) {
      ctx->waitState = 1;
      ctx->waitStatus = static_cast<int>(code);
    }
  } else {
    // Escalate: TerminateProcess is the SIGKILL shape.
    TerminateProcess(hProcess, 1);
    if (WaitForSingleObject(hProcess, 2000) == WAIT_OBJECT_0) {
      DWORD code = 0;
      if (GetExitCodeProcess(hProcess, &code)) {
        ctx->waitState = 1;
        ctx->waitStatus = static_cast<int>(code);
      }
    } else {
      // Alive even after termination: keep the pid (the handle keeps its
      // disposal ability) and let the resume return the no-code shape.
      ctx->waitState = 0;
    }
  }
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
}
// Wait-endpoint bookkeeping: reclaim what is left of a governed run's job
// tree (the job is kill-on-close, but its handle outlives the wait while the
// script keeps the object), record the exit and release the managed
// registration.
static void PtyWaitReclaimWin(LangModuleApi *api, void *obj, long childPid, long code) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0) {
    HANDLE job = GetHandleAttr(api, obj, "__hJob");
    if (job != nullptr) {
      TerminateJobObject(job, 1);
    }
  }
  PtyEmitEventWin(
    api, "process_exit",
    "{\"pid\":" + std::to_string(childPid) + ",\"exitCode\":" + std::to_string(code) + ",\"source\":\"wait\"}");
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, childPid);
  }
}
LangSlot PtyWait(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  // Resume: apply the worker's outcome. A reaped child resets __childPid
  // (one-shot reap); a child that survived TerminateProcess keeps the pid
  // so kill/close/finalizer keep their disposal ability, and wait returns
  // -1 like the no-code-yet shape.
  if (api->coro->ResumeContext(api) != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->coro->ResumeContext(api));
    if (ctx->drainedOutput != nullptr) {
      if (ctx->drainedOutputLen > 0 &&
          memchr(ctx->drainedOutput, '\0', static_cast<size_t>(ctx->drainedOutputLen)) != nullptr) {
        api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
                 api->MakeBytes(api, ctx->drainedOutput, static_cast<size_t>(ctx->drainedOutputLen)), LANG_SET_PUT);
      } else {
        api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
                 MkStr(api, ctx->drainedOutput), LANG_SET_PUT);
      }
    }
    int code = -1;
    const bool reaped = ctx->waitState == 1;
    if (reaped) {
      code = ctx->waitStatus;
      PtyWaitReclaimWin(api, obj, GetChildPid(api, obj), code);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")),
               api->MakeInt(api, -1), LANG_SET_PUT);
    }
    PtyAsyncContextFree(ctx);
    return api->MakeInt(api, code);
  }
  if (GetChildPid(api, obj) < 0) {
    return api->MakeInt(api, -1);
  }
  HANDLE hProcess = GetHandleAttr(api, obj, "__hProcess");
  if (hProcess == nullptr) {
    return api->MakeInt(api, -1);
  }
  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    RaiseErr(api, "RuntimeError", "wait: allocation failed");
    return api->MakeInt(api, -1);
  }
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->winProcessHandle = hProcess;
  ctx->readHandle = GetHandleAttr(api, obj, "__outRead");
  if (api->coro->Frame(api) != nullptr) {
    // Coroutine context: the bounded drain window runs up to ~15s, which
    // would freeze the event loop and every other coroutine. Dispatch the
    // blocking core to the pool and park (the pty read/write shape).
    CoroCompletionHub::Instance().Initialize(api);
    BlockingWorkQueue::Instance().Submit({
      .func = [](void *c) { PtyWaitWorkerWin(static_cast<PtyAsyncContext *>(c)); },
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
  // Finalizer/embedder context: run the blocking core inline on the
  // calling thread.
  PtyWaitWorkerWin(ctx);
  if (ctx->drainedOutput != nullptr) {
    if (ctx->drainedOutputLen > 0 &&
        memchr(ctx->drainedOutput, '\0', static_cast<size_t>(ctx->drainedOutputLen)) != nullptr) {
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
               api->MakeBytes(api, ctx->drainedOutput, static_cast<size_t>(ctx->drainedOutputLen)), LANG_SET_PUT);
    } else {
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__drainedOutput", strlen("__drainedOutput")),
               MkStr(api, ctx->drainedOutput), LANG_SET_PUT);
    }
  }
  int code = -1;
  if (ctx->waitState == 1) {
    code = ctx->waitStatus;
    PtyWaitReclaimWin(api, obj, GetChildPid(api, obj), code);
    api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
  }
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
static void CloseHandles(LangModuleApi *api, void *obj) {
  HANDLE h = GetHandleAttr(api, obj, "__inWrite");
  // Stop the burst and drop the registry entry (which closes the registry's
  // own pipe duplicate) before the original pipe closes. The entry is keyed
  // by the original handle value, so erasing here also keeps a later spawn
  // that reuses the value from inheriting stale handshake state.
  if (h != nullptr) {
    Da1Unregister(h);
  }
  if (h != nullptr) CloseHandle(h);
  h = GetHandleAttr(api, obj, "__outRead");
  if (h != nullptr) CloseHandle(h);
  h = GetHandleAttr(api, obj, "__hProcess");
  if (h != nullptr) CloseHandle(h);
  h = GetHandleAttr(api, obj, "__hJob");
  if (h != nullptr) CloseHandle(h);
  HPCON hpc = static_cast<HPCON>(GetHandleAttr(api, obj, "__hpc"));
  if (hpc != nullptr) ClosePseudoConsole(hpc);
  SetHandleAttr(api, obj, "__inWrite", nullptr);
  SetHandleAttr(api, obj, "__outRead", nullptr);
  SetHandleAttr(api, obj, "__hProcess", nullptr);
  SetHandleAttr(api, obj, "__hJob", nullptr);
  SetHandleAttr(api, obj, "__hpc", nullptr);
}
static LangSlot PtyFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  TerminateChild(api, obj);
  CloseHandles(api, obj);
  return api->MakeVoid(api);
}
LangSlot PtyClose(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  TerminateChild(api, obj);
  CloseHandles(api, obj);
  return api->MakeVoid(api);
}
// ========== PtySetSize ==========
LangSlot PtySetSize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  HPCON hpc = static_cast<HPCON>(GetHandleAttr(api, obj, "__hpc"));
  if (hpc == nullptr) {
    RaiseErr(api, "RuntimeError", "pty.setSize: PTY is not open");
    return api->MakeVoid(api);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "RuntimeError", "pty.setSize: arguments must be (rows, cols)");
    return api->MakeVoid(api);
  }
  if (PtyValidateSizeRange(api, args[0].value.intVal, args[1].value.intVal) != 0) {
    return api->MakeVoid(api);
  }
  int rows = static_cast<int>(args[0].value.intVal);
  int cols = static_cast<int>(args[1].value.intVal);
  COORD size;
  size.X = static_cast<SHORT>(cols);
  size.Y = static_cast<SHORT>(rows);
  HRESULT hr = ResizePseudoConsole(hpc, size);
  if (FAILED(hr)) {
    RaiseErr(api, "RuntimeError", "pty.setSize: ResizePseudoConsole failed");
    return api->MakeVoid(api);
  }
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__rows", strlen("__rows")), api->MakeInt(api, rows),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__cols", strlen("__cols")), api->MakeInt(api, cols),
           LANG_SET_PUT);
  return api->MakeVoid(api);
}
// ========== PtyGetSize ==========
LangSlot PtyGetSize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  if (GetHandleAttr(api, obj, "__hpc") == nullptr) {
    RaiseErr(api, "RuntimeError", "pty.getSize: PTY is not open");
    return api->MakeVoid(api);
  }
  LangSlot rowsSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__rows", strlen("__rows")), LANG_READ_HAND_OUT);
  LangSlot colsSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__cols", strlen("__cols")), LANG_READ_HAND_OUT);
  int rows = (rowsSlot.type == LANG_SLOT_INT) ? static_cast<int>(rowsSlot.value.intVal) : kDefaultRows;
  int cols = (colsSlot.type == LANG_SLOT_INT) ? static_cast<int>(colsSlot.value.intVal) : kDefaultCols;
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "cols"), api->MakeInt(api, cols), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "rows"), api->MakeInt(api, rows), LANG_SET_PUT);
  return dict;
}
#endif  // _WIN32
