#include "posix_compat.h"
// Windows adapter for os.spawn (see the POSIX block in os_adapter.cc for
// the semantic contract). CreateProcess with two anonymous pipes wired onto
// the child's stdin/stdout; stderr passes through to the parent. Handles
// ride the object as pointer attrs; the blocking write/wait run dual-mode
// through the same BlockingWorkQueue + CoroCompletionHub resume shape as
// the POSIX side.
#ifdef _WIN32
#include "os_adapter.h"
#include "os_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"
#include "json_escape.h"
#include <windows.h>
#include <shellapi.h>
#include <cstring>
#include <string>
#include <vector>
// shell32 is delay-loaded: its initialization touches shell folders that an
// AppContainer process cannot reach, and the DllMain failure would keep the
// whole os module from loading in a sandbox. openUrl resolves shell32 on
// demand (see OsOpenUrlWin) and reports a clear error instead.
#pragma comment(lib, "delayimp.lib")
#pragma comment(linker, "/DELAYLOAD:shell32.dll")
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
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
using lang::common::U8ToWide;
// Build a Windows command line from argv, quoting arguments that need it.
// Backslashes must be doubled before a '"' (odd count escapes it) and before
// the closing quote, per CommandLineToArgvW parsing rules; otherwise an arg
// ending in '\' (e.g. a directory path) would be silently corrupted.
static std::string SpawnQuoteArg(const std::string &arg) {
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
static std::string SpawnBuildCommandLine(const std::vector<std::string> &argv) {
  std::string cmdline;
  for (size_t i = 0; i < argv.size(); ++i) {
    if (i > 0) {
      cmdline += " ";
    }
    cmdline += SpawnQuoteArg(argv[i]);
  }
  return cmdline;
}
// Tag for a spawn handle binding: the module-unique static's address mixed
// with an FNV-1a of the attribute name, so each name keys its own binding
// and no other module's Unwrap can match.
static uint64_t SpawnHandleTag(const char *name) {
  static const char tagSpace = 0;
  uint64_t h = reinterpret_cast<uint64_t>(&tagSpace);
  for (const char *p = name; *p != '\0'; ++p) {
    h ^= static_cast<uint64_t>(static_cast<unsigned char>(*p));
    h *= 0x100000001B3ULL;
  }
  return h;
}
static HANDLE SpawnHandle(LangModuleApi *api, void *obj, const char *name) {
  void *ptr = nullptr;
  if (api->object->Unwrap(api, LangSlotObject(obj), SpawnHandleTag(name), &ptr) != LANG_OK) {
    return nullptr;
  }
  return static_cast<HANDLE>(ptr);
}
static void SpawnSetHandle(LangModuleApi *api, void *obj, const char *name, HANDLE h) {
  LangWrapOpts opts{};
  opts.structSize = sizeof(LangWrapOpts);
  opts.data = h;
  opts.tag = SpawnHandleTag(name);
  void *dropped = nullptr;
  // Set semantics: a re-registration under the same name replaces the
  // previous binding.
  api->object->RemoveWrap(api, LangSlotObject(obj), opts.tag, &dropped);
  api->object->Wrap(api, LangSlotObject(obj), &opts);
}
static long SpawnChildPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), LANG_READ_HAND_OUT);
  if (pidSlot.type != LANG_SLOT_INT) {
    return -1;
  }
  return static_cast<long>(pidSlot.value.intVal);
}
// Structured process events ride the VM's event channel (same fields as the
// POSIX arm); used by the probe and the wait endpoints below.
static void SpawnWinRecordExit(LangModuleApi *api, void *obj, long pid, long code, const char *source);
// One non-blocking exit probe (WaitForSingleObject does not block with a 0
// timeout); caches the verdict on the object. Returns -1 while running.
static int SpawnProbeExit(LangModuleApi *api, void *obj) {
  LangSlot codeSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__exitCode", strlen("__exitCode")), LANG_READ_HAND_OUT);
  if (codeSlot.type == LANG_SLOT_INT &&
      api->Get(api, LangSlotObject(obj), api->MakeString(api, "__exited", strlen("__exited")), LANG_READ_HAND_OUT)
          .type == LANG_SLOT_INT) {
    long pidNow = SpawnChildPid(api, obj);
    if (pidNow <= 0) {
      return static_cast<int>(codeSlot.value.intVal);
    }
  }
  HANDLE hProc = SpawnHandle(api, obj, "__proc");
  if (hProc == nullptr) {
    return -1;
  }
  const long childPid = SpawnChildPid(api, obj);
  DWORD r = WaitForSingleObject(hProc, 0);
  if (r != WAIT_OBJECT_0) {
    return -1;
  }
  DWORD code = 0;
  if (!GetExitCodeProcess(hProc, &code)) {
    return -1;
  }
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
           LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exitCode", strlen("__exitCode")),
           api->MakeInt(api, static_cast<long>(code)), LANG_SET_PUT);
  SpawnWinRecordExit(api, obj, childPid, static_cast<long>(code), "spawn");
  return static_cast<int>(code);
}
// Close the parent-side pipe handles; idempotent (null attr = closed).
static void SpawnCloseFds(LangModuleApi *api, void *obj) {
  HANDLE inWr = SpawnHandle(api, obj, "__stdinWr");
  if (inWr != nullptr) {
    CloseHandle(inWr);
    SpawnSetHandle(api, obj, "__stdinWr", nullptr);
  }
  HANDLE outRd = SpawnHandle(api, obj, "__stdoutRd");
  if (outRd != nullptr) {
    CloseHandle(outRd);
    SpawnSetHandle(api, obj, "__stdoutRd", nullptr);
  }
}
// Structured process events ride the VM's event channel (same fields as the
// POSIX arm).
static void SpawnWinEmit(LangModuleApi *api, const char *type, const std::string &details) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->EmitEvent != nullptr) {
    vmApi->EmitEvent(api, type, details.c_str());
  }
}
// Wait/finalize bookkeeping: reclaim what is left of a governed run's job
// tree (the job is kill-on-close, but its handle outlives the wait while the
// script keeps the object), record the exit and release the managed
// registration.
static void SpawnWinRecordExit(LangModuleApi *api, void *obj, long pid, long code, const char *source) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->IsGovernedRun != nullptr && vmApi->IsGovernedRun(api) != 0) {
    HANDLE job = SpawnHandle(api, obj, "__hJob");
    if (job != nullptr) {
      TerminateJobObject(job, 1);
    }
  }
  if (vmApi != nullptr && vmApi->UnregisterManagedProcess != nullptr) {
    vmApi->UnregisterManagedProcess(api, pid);
  }
  SpawnWinEmit(api, "process_exit",
               "{\"pid\":" + std::to_string(pid) + ",\"exitCode\":" + std::to_string(code) + ",\"source\":\"" +
                 std::string(source) + "\"}");
}
// The write side may block on a full pipe (the child protocol reads on
// demand). Coroutine context dispatches the full-write loop to the blocking
// queue and yields; the resume extracts the verdict. A dead child surfaces
// as ERROR_BROKEN_PIPE / ERROR_NO_DATA -- the EPIPE counterpart.
static LangSlot SpawnWinWritePayload(LangModuleApi *api, void *self, const char *data, size_t total);
// write() is the TEXT contract: the native slot boundary flattens strings to
// C strings, so an embedded NUL truncates the payload (pinned by the
// spawn-edges test). Binary payloads take writeBytes.
LangSlot OsSpawnWinWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // The resume branch stays FIRST (the dual-mode contract the resume_free
  // UT pins): arg validation may only run in a fresh call.
  if (api->coro->ResumeContext(api) != nullptr) {
    return SpawnWinWritePayload(api, LangReceiverPtr(api), "", 0);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "spawn.write requires a string");
    return api->MakeVoid(api);
  }
  return SpawnWinWritePayload(api, LangReceiverPtr(api), args[0].value.strVal, strlen(args[0].value.strVal));
}
LangSlot OsSpawnWinWriteBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (api->coro->ResumeContext(api) != nullptr) {
    return SpawnWinWritePayload(api, LangReceiverPtr(api), "", 0);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_BYTES) {
    RaiseErr(api, "TypeError", "spawn.writeBytes requires bytes");
    return api->MakeVoid(api);
  }
  const auto *buf = static_cast<const LangBytesBuffer *>(args[0].value.ptrVal);
  return SpawnWinWritePayload(api, LangReceiverPtr(api), buf->data, buf->len);
}
static LangSlot SpawnWinWritePayload(LangModuleApi *api, void *self, const char *data, size_t total) {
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
  HANDLE inWr = SpawnHandle(api, self, "__stdinWr");
  if (inWr == nullptr) {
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
      DWORD written = 0;
      if (WriteFile(inWr, data + off, static_cast<DWORD>(total - off), &written, nullptr) && written > 0) {
        off += written;
        continue;
      }
      DWORD err = GetLastError();
      writeErr = (err == ERROR_BROKEN_PIPE || err == ERROR_NO_DATA) ? 1 : 2;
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
  ctx->handleVal = inWr;
  ctx->resultStr = static_cast<char *>(malloc(total));
  memcpy(ctx->resultStr, data, total);
  ctx->resultStrLen = total;
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        HANDLE h = static_cast<HANDLE>(oc->handleVal);
        size_t off = 0;
        while (off < static_cast<size_t>(oc->resultStrLen)) {
          DWORD written = 0;
          if (WriteFile(h, oc->resultStr + off, static_cast<DWORD>(static_cast<size_t>(oc->resultStrLen) - off),
                        &written, nullptr) &&
              written > 0) {
            off += written;
            continue;
          }
          DWORD err = GetLastError();
          oc->errorMsg =
            strdup((err == ERROR_BROKEN_PIPE || err == ERROR_NO_DATA) ? "spawn.write: broken pipe (child exited)"
                                                                      : "spawn.write: write failed");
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
            LangWakeOpts wakeOpts{};
            wakeOpts.structSize = sizeof(LangWakeOpts);
            wakeOpts.frame = oc->langCoro;
            wakeOpts.ioContext = oc;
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
    parkOpts.cleanup = OsCoroContextCleanup;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      // A nested-native park refusal: the pending RuntimeError is raised at
      // the call boundary; return MakeVoid without further VM calls.
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}
// The reaper: blocking WaitForSingleObject + exit code, dual-mode.
LangSlot OsSpawnWinWait(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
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
      OsAsyncContextFree(ctx);
      RaiseErr(api, "OSError", msg.c_str());
      return api->MakeInt(api, -1);
    }
    int code = static_cast<int>(ctx->resultInt);
    OsAsyncContextFree(ctx);
    const long childPid = SpawnChildPid(api, self);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exitCode", strlen("__exitCode")),
             api->MakeInt(api, code), LANG_SET_PUT);
    if (childPid > 0) {
      SpawnWinRecordExit(api, self, childPid, code, "spawn");
    }
    SpawnCloseFds(api, self);
    return api->MakeInt(api, code);
  }
  // Fast path: already reaped (exited() or wait() ran earlier).
  int probed = SpawnProbeExit(api, self);
  if (probed >= 0) {
    SpawnCloseFds(api, self);
    return api->MakeInt(api, probed);
  }
  HANDLE hProc = SpawnHandle(api, self, "__proc");
  if (hProc == nullptr) {
    RaiseErr(api, "OSError", "spawn.wait: no running child");
    return api->MakeInt(api, -1);
  }
  if (api->coro->Frame(api) == nullptr) {
    api->vm->BeginNativeWait(api);
    WaitForSingleObject(hProc, INFINITE);
    api->vm->EndNativeWait(api);
    DWORD code = 0;
    if (!GetExitCodeProcess(hProc, &code)) {
      RaiseErr(api, "OSError", "spawn.wait: exit code query failed");
      return api->MakeInt(api, -1);
    }
    const long childPid = SpawnChildPid(api, self);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__childPid", strlen("__childPid")), api->MakeInt(api, -1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
             LANG_SET_PUT);
    api->Set(api, LangSlotObject(self), api->MakeString(api, "__exitCode", strlen("__exitCode")),
             api->MakeInt(api, static_cast<long>(code)), LANG_SET_PUT);
    if (childPid > 0) {
      SpawnWinRecordExit(api, self, childPid, static_cast<long>(code), "spawn");
    }
    SpawnCloseFds(api, self);
    return api->MakeInt(api, static_cast<int>(code));
  }
  // Coroutine context: blocking wait on a worker, then resume.
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->handleVal = hProc;
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
        HANDLE h = static_cast<HANDLE>(oc->handleVal);
        WaitForSingleObject(h, INFINITE);
        DWORD code = 0;
        if (!GetExitCodeProcess(h, &code)) {
          oc->errorMsg = strdup("spawn.wait: exit code query failed");
          return;
        }
        oc->resultInt = static_cast<long>(code);
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            LangWakeOpts wakeOpts{};
            wakeOpts.structSize = sizeof(LangWakeOpts);
            wakeOpts.frame = oc->langCoro;
            wakeOpts.ioContext = oc;
            int delivered = LANG_WAKE_REJECTED;
            api->coro->Wake(api, &wakeOpts, &delivered);
          },
          c);
      },
  });
  // Suspension point: the resume re-enters at the top with resumeContext
  // and everything below never runs on the normal path.
  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    parkOpts.cleanup = OsCoroContextCleanup;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
      // A nested-native park refusal: the pending RuntimeError is raised at
      // the call boundary; return MakeVoid without further VM calls.
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}
// Non-blocking drain of the child's stdout. Returns "" when nothing is
// available; the handle closes itself on EOF so later calls stay "".
// WaitForSingleObject on an anonymous pipe read handle can return
// WAIT_OBJECT_0 spuriously when the pipe is empty; PeekNamedPipe is the
// data-availability gate (the same pattern the pty win adapter uses).
static LangSlot SpawnWinDrain(LangModuleApi *api, void *obj, bool decode) {
  HANDLE outRd = SpawnHandle(api, obj, "__stdoutRd");
  if (outRd == nullptr) {
    return decode ? api->MakeString(api, "", 0) : api->MakeBytes(api, "", 0);
  }
  std::string out;
  char buf[8192];
  for (;;) {
    DWORD avail = 0;
    if (!PeekNamedPipe(outRd, nullptr, 0, nullptr, &avail, nullptr)) {
      // The child closed its stdout (usually exiting): EOF.
      DWORD err = GetLastError();
      if (err == ERROR_BROKEN_PIPE) {
        CloseHandle(outRd);
        SpawnSetHandle(api, obj, "__stdoutRd", nullptr);
      }
      break;
    }
    if (avail == 0) {
      break;
    }
    DWORD n = 0;
    DWORD want = avail < sizeof(buf) ? avail : sizeof(buf);
    if (!ReadFile(outRd, buf, want, &n, nullptr) || n == 0) {
      DWORD err = GetLastError();
      if (err == ERROR_BROKEN_PIPE) {
        CloseHandle(outRd);
        SpawnSetHandle(api, obj, "__stdoutRd", nullptr);
      }
      break;
    }
    out.append(buf, static_cast<size_t>(n));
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
    return api->MakeString(api, clean.data(), clean.size());
  }
  return api->MakeBytes(api, out.data(), out.size());
}
static LangSlot OsSpawnWinRead(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return SpawnWinDrain(api, LangReceiverPtr(api), true);
}
static LangSlot OsSpawnWinReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return SpawnWinDrain(api, LangReceiverPtr(api), false);
}
static LangSlot OsSpawnWinCloseStdin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  HANDLE inWr = SpawnHandle(api, obj, "__stdinWr");
  if (inWr != nullptr) {
    CloseHandle(inWr);
    SpawnSetHandle(api, obj, "__stdinWr", nullptr);
  }
  return api->MakeVoid(api);
}
static LangSlot OsSpawnWinExited(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  SpawnProbeExit(api, LangReceiverPtr(api));
  // Report the reaped verdict from the attribute, not from the probed code:
  // a fail-fast death on Windows carries the 0xC0000409 status, which is
  // negative as an int32 and would read as "still running".
  LangSlot exited =
    api->Get(api, api->Receiver(api), api->MakeString(api, "__exited", strlen("__exited")), LANG_READ_HAND_OUT);
  return api->MakeBool(api, exited.type == LANG_SLOT_INT && exited.value.intVal != 0 ? 1 : 0);
}
static LangSlot OsSpawnWinExitCode(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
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
static LangSlot OsSpawnWinPid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return api->MakeInt(api, SpawnChildPid(api, LangReceiverPtr(api)));
}
// Finalize: close pipe handles and make sure no zombie survives a collected
// handle. A still-running child at collection time gets TerminateProcess --
// the same contract as the pty win finalize.
static LangSlot OsSpawnWinFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot objSlot = api->Receiver(api);
  void *obj = LangSlotPtr(&objSlot);
  HANDLE hProc = SpawnHandle(api, obj, "__proc");
  if (hProc != nullptr) {
    int probed = SpawnProbeExit(api, obj);
    if (probed < 0) {
      TerminateProcess(hProc, 1);
      WaitForSingleObject(hProc, 2000);
      DWORD code = 0;
      GetExitCodeProcess(hProc, &code);
      const long childPid = SpawnChildPid(api, obj);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__childPid", strlen("__childPid")),
               api->MakeInt(api, -1), LANG_SET_PUT);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exited", strlen("__exited")), api->MakeInt(api, 1),
               LANG_SET_PUT);
      api->Set(api, LangSlotObject(obj), api->MakeString(api, "__exitCode", strlen("__exitCode")),
               api->MakeInt(api, static_cast<long>(code)), LANG_SET_PUT);
      if (childPid > 0) {
        SpawnWinRecordExit(api, obj, childPid, static_cast<long>(code), "finalize");
      }
    }
    CloseHandle(hProc);
    SpawnSetHandle(api, obj, "__proc", nullptr);
  }
  HANDLE job = SpawnHandle(api, obj, "__hJob");
  if (job != nullptr) {
    CloseHandle(job);
    SpawnSetHandle(api, obj, "__hJob", nullptr);
  }
  SpawnCloseFds(api, obj);
  return api->MakeVoid(api);
}
LangSlot OsSpawnWin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  std::vector<std::string> argv;
  if (!BuildSpawnArgv(api, args, argc, argv, "spawn", false)) {
    return api->MakeVoid(api);
  }
  SECURITY_ATTRIBUTES inherit = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE inRd = nullptr;
  HANDLE inWr = nullptr;
  HANDLE outRd = nullptr;
  HANDLE outWr = nullptr;
  if (!CreatePipe(&inRd, &inWr, &inherit, 0) || !CreatePipe(&outRd, &outWr, &inherit, 0)) {
    RaiseErr(api, "OSError", "spawn: pipe failed");
    return api->MakeVoid(api);
  }
  // The parent-side ends must NOT leak into the child.
  SetHandleInformation(inWr, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(outRd, HANDLE_FLAG_INHERIT, 0);
  std::string utf8Cmd = SpawnBuildCommandLine(argv);
  std::wstring wcmd = U8ToWide(utf8Cmd.c_str());
  STARTUPINFOW si = {};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = inRd;
  si.hStdOutput = outWr;
  si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  PROCESS_INFORMATION pi = {};
  BOOL ok = CreateProcessW(nullptr, const_cast<wchar_t *>(wcmd.c_str()), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &si, &pi);
  // The child owns its ends from here either way.
  CloseHandle(inRd);
  CloseHandle(outWr);
  if (!ok) {
    CloseHandle(inWr);
    CloseHandle(outRd);
    RaiseErr(api, "OSError", "spawn: CreateProcess failed");
    return api->MakeVoid(api);
  }
  // Every managed spawn on Windows runs inside a kill-on-close job, so the
  // whole descendant tree dies with the handle or a governed terminate.
  HANDLE job = OsWinCreateKillOnCloseJob(pi.hProcess);
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  if (obj.type != LANG_SLOT_OBJECT) {
    if (job != nullptr) {
      TerminateJobObject(job, 1);
      CloseHandle(job);
    }
    TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(inWr);
    CloseHandle(outRd);
    return api->MakeVoid(api);
  }
  SpawnSetHandle(api, obj.value.ptrVal, "__stdinWr", inWr);
  SpawnSetHandle(api, obj.value.ptrVal, "__stdoutRd", outRd);
  SpawnSetHandle(api, obj.value.ptrVal, "__proc", pi.hProcess);
  SpawnSetHandle(api, obj.value.ptrVal, "__hJob", job);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__childPid", strlen("__childPid")),
           api->MakeInt(api, static_cast<long>(pi.dwProcessId)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__exited", strlen("__exited")),
           api->MakeInt(api, 0), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__exitCode", strlen("__exitCode")),
           api->MakeInt(api, -1), LANG_SET_PUT);
  CloseHandle(pi.hThread);
  {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->RegisterManagedProcess != nullptr) {
      vmApi->RegisterManagedProcess(api, static_cast<long>(pi.dwProcessId), 0);
    }
  }
  {
    std::string argvJson = "[";
    for (size_t i = 0; i < argv.size(); ++i) {
      if (i > 0) {
        argvJson += ",";
      }
      argvJson += ModuleJsonString(argv[i]);
    }
    argvJson += "]";
    SpawnWinEmit(api, "process_spawn",
                 "{\"pid\":" + std::to_string(static_cast<long>(pi.dwProcessId)) + ",\"exe\":" +
                   ModuleJsonString(argv[0]) + ",\"argv\":" + argvJson + ",\"pty\":false,\"group\":false}");
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "write", strlen("write")),
           NewFn(api, OsSpawnWinWrite, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "writeBytes", strlen("writeBytes")),
           NewFn(api, OsSpawnWinWriteBytes, nullptr, 1, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "read", strlen("read")),
           NewFn(api, OsSpawnWinRead, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "readBytes", strlen("readBytes")),
           NewFn(api, OsSpawnWinReadBytes, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "closeStdin", strlen("closeStdin")),
           NewFn(api, OsSpawnWinCloseStdin, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "exited", strlen("exited")),
           NewFn(api, OsSpawnWinExited, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "exitCode", strlen("exitCode")),
           NewFn(api, OsSpawnWinExitCode, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "wait", strlen("wait")),
           NewFn(api, OsSpawnWinWait, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "pid", strlen("pid")),
           NewFn(api, OsSpawnWinPid, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, OsSpawnWinFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  return obj;
}
// Windows arm of os.openUrl. The shared entry point (os_adapter.cc) already
// validated the URL; ShellExecuteW with the "open" verb hands it to the
// default handler. Values <= 32 are documented failure codes. shell32 loads
// on demand: a sandboxed (AppContainer) process cannot initialize it, and
// that surfaces as a clear openUrl error instead of a module load failure.
LangSlot OsOpenUrlWin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "openUrl requires (url: str)");
    return api->MakeVoid(api);
  }
  if (LoadLibraryW(L"shell32.dll") == nullptr) {
    RaiseErr(api, "OSError", "openUrl: shell32 is unavailable in this environment");
    return api->MakeVoid(api);
  }
  std::wstring wurl = U8ToWide(args[0].value.strVal);
  HINSTANCE rc = ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<intptr_t>(rc) <= 32) {
    std::string msg = "openUrl: ShellExecuteW failed with code " + std::to_string(reinterpret_cast<intptr_t>(rc));
    RaiseErr(api, "OSError", msg.c_str());
  }
  return api->MakeVoid(api);
}
#endif  // _WIN32
