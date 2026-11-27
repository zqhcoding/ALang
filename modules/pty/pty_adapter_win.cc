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

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using lang::common::U8ToWide;

static LangSlot PtyFinalize(LangModuleApi *api, LangSlot *args, int argc);

static const int kPtyBufSize = 65536;
static const int kDefaultRows = 24;
static const int kDefaultCols = 80;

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

static HANDLE GetHandleAttr(LangModuleApi *api, void *obj, const char *name) {
  LangSlot s = api->GetAttr(api, obj, name);
  if (s.type != LANG_SLOT_PTR) {
    return nullptr;
  }
  return static_cast<HANDLE>(s.value.ptrVal);
}

static void SetHandleAttr(LangModuleApi *api, void *obj, const char *name, HANDLE h) {
  api->SetAttr(api, obj, name, api->MakePtr(h));
}

static long GetChildPid(LangModuleApi *api, void *obj) {
  LangSlot pidSlot = api->GetAttr(api, obj, "__childPid");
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
    api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
    return;
  }

  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");
  if (inWrite != nullptr) {
    char ctrlC = '\x03';
    DWORD written = 0;
    WriteFile(inWrite, &ctrlC, 1, &written, nullptr);
  }

  DWORD r = WaitForSingleObject(hProcess, 2000);
  if (r != WAIT_OBJECT_0) {
    TerminateProcess(hProcess, 1);
    WaitForSingleObject(hProcess, 1000);
  }
  api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
}

// ========== Startup DA1 response burst (fallback) ==========

// Burst worker state. Owned exclusively by the work queue (allocated in
// PtySpawn, deleted in Da1BurstWorker). The registry (da1_handshake) owns
// the pipe and the cancel flag; the worker only keeps its own cancel copy
// so a pty closed (or even a handle value reused by a later spawn) stops
// this burst instead of redirecting it.
struct Da1BurstWorkerCtx {
  void *key = nullptr;  // registry key: the ORIGINAL inWrite handle value
  std::shared_ptr<std::atomic<bool>> cancel;
};

// Fallback for the window before the host reads any output: write the DA1
// response once per ~100ms tick over ~1s after spawn. The deterministic
// path is query-driven - the output read path answers any DA1 query it
// sees (Da1OnOutputChunk) - and it stops this burst as soon as it fires.
static void Da1BurstWorker(void *ctx) {
  auto *w = static_cast<Da1BurstWorkerCtx *>(ctx);
  for (int i = 0; i < 10; ++i) {
    Sleep(100);
    if (w->cancel->load(std::memory_order_relaxed) || !Da1BurstTick(w->key)) {
      break;
    }
  }
  delete w;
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
  std::string cmdline = BuildCommandLine(argv);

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
    api->ThrowError(api, "pty.spawn: CreatePipe failed");
    return api->MakeVoid();
  }
  if (!SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0) ||
      !SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    api->ThrowError(api, "pty.spawn: SetHandleInformation failed");
    return api->MakeVoid();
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
    api->ThrowError(api, "pty.spawn: CreatePseudoConsole failed");
    return api->MakeVoid();
  }

  // Attach the child to the pseudo console via the thread attribute list and
  // let the system set up the child's standard handles (a pseudo-console
  // input/output pair). This mirrors Windows Terminal's
  // ConptyConnection::_LaunchAttachedClient: STARTF_USESTDHANDLES is set but
  // hStdInput/hStdOutput/hStdError stay NULL (zero-initialized), so the
  // pseudo-console attachment wires the child's console handles. Do NOT pass
  // the ConPTY pipes as the child's std handles: the child's stdin then becomes
  // a raw pipe that console reads (GetConsoleMode / cmd.exe input) fail on, so
  // interactive input never reaches the child.
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;

  SIZE_T sz = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &sz);
  si.lpAttributeList = static_cast<PPROC_THREAD_ATTRIBUTE_LIST>(malloc(sz));
  if (si.lpAttributeList == nullptr || !InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &sz)) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    ClosePseudoConsole(hpc);
    api->ThrowError(api, "pty.spawn: InitializeProcThreadAttributeList failed");
    return api->MakeVoid();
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
    api->ThrowError(api, "pty.spawn: UpdateProcThreadAttribute failed");
    return api->MakeVoid();
  }

  std::wstring wcmdline = U8ToWide(cmdline.c_str());
  BOOL ok = CreateProcessW(nullptr, const_cast<wchar_t *>(wcmdline.c_str()), nullptr, nullptr, FALSE,
                           EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &si.StartupInfo, &pi);
  if (!ok) {
    CloseHandle(inRead);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    CloseHandle(outWrite);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    ClosePseudoConsole(hpc);
    api->ThrowError(api, "pty.spawn: CreateProcess failed");
    return api->MakeVoid();
  }

  CloseHandle(inRead);
  CloseHandle(outWrite);
  CloseHandle(pi.hThread);
  DeleteProcThreadAttributeList(si.lpAttributeList);
  free(si.lpAttributeList);

  // ConPTY arms its input parser for DA1 responses some time after spawn
  // and discards everything written before that, so the response must be
  // delivered after the parser is up. Two mechanisms cover both timing
  // extremes:
  //   - query-driven (deterministic): the output read path answers any DA1
  //     query (ESC[c) it sees in the stream, so the response lands exactly
  //     when ConPTY shows the query - see Da1OnOutputChunk.
  //   - a short blind burst on a worker thread (~1s) as the fallback for
  //     the window before the host reads output at all.
  // The registry writes through its own duplicate of the input pipe, so
  // PtyClose may close the original at any time; PtyWrite and the
  // query-driven answer both cancel the burst via the shared flag.
  {
    HANDLE pipeDup = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), inWrite, GetCurrentProcess(), &pipeDup, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
      auto *w = new Da1BurstWorkerCtx();
      w->key = inWrite;
      w->cancel = std::make_shared<std::atomic<bool>>(false);
      Da1Register(inWrite, pipeDup, w->cancel);
      BlockingWorkQueue::Instance().Submit({
        .func = Da1BurstWorker,
        .ctx = w,
        .onComplete = nullptr,
      });
    }
  }

  LangSlot obj = api->MakeObject(api);
  if (obj.type != LANG_SLOT_OBJECT) {
    TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    CloseHandle(inWrite);
    CloseHandle(outRead);
    ClosePseudoConsole(hpc);
    return api->MakeVoid();
  }

  SetHandleAttr(api, obj.value.objVal, "__hpc", hpc);
  SetHandleAttr(api, obj.value.objVal, "__inWrite", inWrite);
  SetHandleAttr(api, obj.value.objVal, "__outRead", outRead);
  SetHandleAttr(api, obj.value.objVal, "__hProcess", pi.hProcess);
  api->SetAttr(api, obj.value.objVal, "__childPid", api->MakeInt(static_cast<long>(pi.dwProcessId)));
  api->SetAttr(api, obj.value.objVal, "__rows", api->MakeInt(rows));
  api->SetAttr(api, obj.value.objVal, "__cols", api->MakeInt(cols));

  api->RegisterObjectMethodN(api, obj.value.objVal, "write", PtyWrite, 1, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "read", PtyRead, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "readBytes", PtyReadBytes, -1, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "poll", PtyPoll, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "pid", PtyPid, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "wait", PtyWait, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "kill", PtyKill, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "close", PtyClose, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "setSize", PtySetSize, 2, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "getSize", PtyGetSize, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "__finalize", PtyFinalize, 0, nullptr);

  return obj;
}

// ========== PtyWrite ==========

LangSlot PtyWrite(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");
  if (inWrite == nullptr) {
    api->ThrowError(api, "pty.write: PTY is not open");
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "pty.write: argument must be a string");
    return api->MakeVoid();
  }

  const char *data = args[0].value.strVal;
  size_t len = LangSlotStrLen(&args[0]);
  if (len == 0) {
    return api->MakeInt(0);
  }

  // A user write means input delivery is already flowing: stop the startup
  // DA1 burst so its late responses cannot race the keystrokes inside
  // ConPTY's input parser (a key written next to a late DA1 response can be
  // swallowed). Query-driven answering stays armed, so later DA1 queries
  // from the child still get answered.
  //
  // The swallow window is broader than DA1: any sustained child output can
  // drop input bytes before they ever become console input records (measured
  // ~25% loss per injected key against a 50fps repaint storm, reproducible
  // with a zero-ALang native child - control under tests/pty/conpty_drop/,
  // guard tests/pty/test_pty_conpty_repaint_key_delivery.al).
  // Buffering a frame into a single output write narrows the window ~6x but
  // cannot close it; there is no in-process detection or recovery (the write
  // always reports success, no ACK channel exists). Downstream TUI harnesses
  // that need lossless injection must apply an application-level ack+retry.
  Da1CancelBurst(inWrite);

  size_t total = 0;
  while (total < len) {
    DWORD written = 0;
    if (!WriteFile(inWrite, data + total, static_cast<DWORD>(len - total), &written, nullptr) || written == 0) {
      api->ThrowError(api, "pty.write: write failed");
      return api->MakeInt(0);
    }
    total += written;
  }

  return api->MakeInt(static_cast<long>(total));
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

LangSlot PtyRead(LangModuleApi *api, LangSlot *args, int argc) {
  if (api->resumeContext != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->resumeContext);
    if (ctx->errorMsg != nullptr) {
      // Throw paths bypass the call-end sweep: free the context (and its
      // malloc'd message) before throwing -- copy into a std::string and
      // convert only at the throw boundary.
      std::string msg(ctx->errorMsg);
      PtyAsyncContextFree(ctx);
      api->ThrowError(api, msg.c_str());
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
  HANDLE outRead = GetHandleAttr(api, obj, "__outRead");
  if (outRead == nullptr) {
    api->ThrowError(api, "pty.read: PTY is not open");
    return api->MakeString("");
  }
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");

  int timeoutMs = 1000;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    timeoutMs = static_cast<int>(args[0].value.intVal);
    if (timeoutMs < 0) {
      // Negative timeout: wait indefinitely for data.
      timeoutMs = -1;
    }
  }

  if (api->heapFrame == nullptr) {
    char buf[kPtyBufSize];
    DWORD waitMs = (timeoutMs < 0) ? INFINITE : static_cast<DWORD>(timeoutMs);
    int n = PtyReadPipe(outRead, buf, sizeof(buf) - 1, waitMs);
    if (n > 0) {
      // Deterministic DA1 handshake: if this chunk carries the query,
      // answer it now (also stops the startup fallback burst).
      Da1OnOutputChunk(inWrite, buf, n);
      buf[n] = '\0';
      return api->MakeString(buf);
    }
    return api->MakeString("");
  }

  CoroCompletionHub::Instance().Initialize(api);

  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    api->ThrowError(api, "pty.read: allocation failed");
    return api->MakeString("");
  }
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutMs = timeoutMs;
  ctx->readHandle = outRead;
  ctx->da1Key = inWrite;

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        DWORD waitMs = (pc->timeoutMs < 0) ? INFINITE : static_cast<DWORD>(pc->timeoutMs);
        int n = PtyReadPipe(pc->readHandle, buf, sizeof(buf) - 1, waitMs);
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
            api->CoroUnblock(api, pc->langCoro, pc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, PtyCoroContextCleanup);
  return api->MakeString("");
}

// ========== PtyReadBytes (bytes-returning read; mirrors the POSIX arm) ==========

LangSlot PtyReadBytes(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: hand the result bytes to the VM (MakeBytes transfers on return;
  // no decode step -- the raw chunk is the contract).
  if (api->resumeContext != nullptr) {
    PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(api->resumeContext);
    LangSlot result;
    if (ctx->errorMsg != nullptr) {
      // Throw paths bypass the call-end sweep: free the context (and its
      // malloc'd message) before throwing -- copy into a std::string and
      // convert only at the throw boundary.
      std::string msg(ctx->errorMsg);
      PtyAsyncContextFree(ctx);
      api->ThrowTypedError(api, "OSError", msg.c_str());
      return api->MakeBytes(api, "", 0);
    }
    if (ctx->resultStr != nullptr && ctx->resultStrLen > 0) {
      result = api->MakeBytes(api, ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    PtyAsyncContextFree(ctx);
    return result;
  }

  void *obj = api->namespaceObj;
  HANDLE outRead = GetHandleAttr(api, obj, "__outRead");
  if (outRead == nullptr) {
    api->ThrowTypedError(api, "OSError", "pty.readBytes: PTY is not open");
    return api->MakeBytes(api, "", 0);
  }
  HANDLE inWrite = GetHandleAttr(api, obj, "__inWrite");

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

  if (api->heapFrame == nullptr) {
    // Direct (non-coroutine) context: blocking poll+read on the caller thread.
    char buf[kPtyBufSize];
    DWORD waitMs = (timeoutMs < 0) ? INFINITE : static_cast<DWORD>(timeoutMs);
    int n = PtyReadPipe(outRead, buf, sizeof(buf), waitMs);
    if (n > 0) {
      // Deterministic DA1 handshake: if this chunk carries the query, answer
      // it now (parity with pty.read).
      Da1OnOutputChunk(inWrite, buf, n);
      return api->MakeBytes(api, buf, static_cast<size_t>(n));
    }
    return api->MakeBytes(api, "", 0);
  }

  // Coroutine context: dispatch the blocking read to the worker pool so the
  // event loop is not starved (parity with pty.read).
  CoroCompletionHub::Instance().Initialize(api);

  PtyAsyncContext *ctx = static_cast<PtyAsyncContext *>(calloc(1, sizeof(PtyAsyncContext)));
  if (ctx == nullptr) {
    api->ThrowTypedError(api, "OSError", "pty.readBytes: allocation failed");
    return api->MakeBytes(api, "", 0);
  }
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutMs = timeoutMs;
  ctx->readHandle = outRead;
  ctx->da1Key = inWrite;

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *pc = static_cast<PtyAsyncContext *>(c);
        char buf[kPtyBufSize];
        DWORD waitMs = (pc->timeoutMs < 0) ? INFINITE : static_cast<DWORD>(pc->timeoutMs);
        int n = PtyReadPipe(pc->readHandle, buf, sizeof(buf), waitMs);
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
            api->CoroUnblock(api, pc->langCoro, pc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, PtyCoroContextCleanup);
  return api->MakeBytes(api, "", 0);
}

// ========== PtyPoll ==========
// Returns true when the child process is still alive, false when it has
// exited or has already been reaped by wait().

LangSlot PtyPoll(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  if (GetChildPid(api, obj) < 0) {
    return api->MakeBool(0);  // already reaped
  }
  HANDLE hProcess = GetHandleAttr(api, obj, "__hProcess");
  if (hProcess == nullptr) {
    return api->MakeBool(0);
  }
  DWORD r = WaitForSingleObject(hProcess, 0);
  // WAIT_OBJECT_0 means the process has exited; anything else (WAIT_TIMEOUT)
  // means it is still running.
  return api->MakeBool(r != WAIT_OBJECT_0);
}

// ========== PtyPid ==========

LangSlot PtyPid(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  return api->MakeInt(GetChildPid(api, obj));
}

// ========== PtyWait ==========

LangSlot PtyWait(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  if (GetChildPid(api, obj) < 0) {
    return api->MakeInt(-1);
  }
  HANDLE hProcess = GetHandleAttr(api, obj, "__hProcess");
  if (hProcess == nullptr) {
    return api->MakeInt(-1);
  }

  WaitForSingleObject(hProcess, INFINITE);
  DWORD code = 0;
  if (!GetExitCodeProcess(hProcess, &code)) {
    return api->MakeInt(-1);
  }
  // Reap is one-shot: subsequent wait() returns -1, poll() returns false.
  api->SetAttr(api, obj, "__childPid", api->MakeInt(-1));
  return api->MakeInt(static_cast<long>(code));
}

// ========== PtyKill ==========

LangSlot PtyKill(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  TerminateChild(api, obj);
  return api->MakeVoid();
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
  HPCON hpc = static_cast<HPCON>(GetHandleAttr(api, obj, "__hpc"));
  if (hpc != nullptr) ClosePseudoConsole(hpc);

  SetHandleAttr(api, obj, "__inWrite", nullptr);
  SetHandleAttr(api, obj, "__outRead", nullptr);
  SetHandleAttr(api, obj, "__hProcess", nullptr);
  SetHandleAttr(api, obj, "__hpc", nullptr);
}

static LangSlot PtyFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  TerminateChild(api, obj);
  CloseHandles(api, obj);
  return api->MakeVoid();
}

LangSlot PtyClose(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  TerminateChild(api, obj);
  CloseHandles(api, obj);
  return api->MakeVoid();
}

// ========== PtySetSize ==========

LangSlot PtySetSize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  HPCON hpc = static_cast<HPCON>(GetHandleAttr(api, obj, "__hpc"));
  if (hpc == nullptr) {
    api->ThrowError(api, "pty.setSize: PTY is not open");
    return api->MakeVoid();
  }

  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    api->ThrowError(api, "pty.setSize: arguments must be (rows, cols)");
    return api->MakeVoid();
  }

  int rows = static_cast<int>(args[0].value.intVal);
  int cols = static_cast<int>(args[1].value.intVal);
  COORD size;
  size.X = static_cast<SHORT>(cols);
  size.Y = static_cast<SHORT>(rows);
  HRESULT hr = ResizePseudoConsole(hpc, size);
  if (FAILED(hr)) {
    api->ThrowError(api, "pty.setSize: ResizePseudoConsole failed");
    return api->MakeVoid();
  }

  api->SetAttr(api, obj, "__rows", api->MakeInt(rows));
  api->SetAttr(api, obj, "__cols", api->MakeInt(cols));
  return api->MakeVoid();
}

// ========== PtyGetSize ==========

LangSlot PtyGetSize(LangModuleApi *api, LangSlot *args, int argc) {
  void *obj = api->namespaceObj;
  if (GetHandleAttr(api, obj, "__hpc") == nullptr) {
    api->ThrowError(api, "pty.getSize: PTY is not open");
    return api->MakeVoid();
  }

  LangSlot rowsSlot = api->GetAttr(api, obj, "__rows");
  LangSlot colsSlot = api->GetAttr(api, obj, "__cols");
  int rows = (rowsSlot.type == LANG_SLOT_INT) ? static_cast<int>(rowsSlot.value.intVal) : kDefaultRows;
  int cols = (colsSlot.type == LANG_SLOT_INT) ? static_cast<int>(colsSlot.value.intVal) : kDefaultCols;

  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(cols));
  api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(rows));
  return dict;
}

#endif  // _WIN32
