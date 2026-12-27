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

// Stdin/stdout paths: the event-loop readiness callbacks, the input
// queue and synchronous readers, the stdin/stdout instructions and
// the cooperative stdout writer, and the watcher registration,
// extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "common/json_escape.h"
#include "vm/core/io/terminal.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#else
#include <windows.h>
#include <io.h>
// fd-0 shims carried from the vm.cc preamble (the sync stdin reader and the
// readiness callback are shared between the POSIX and Windows arms).
#define read _read
#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif
#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#endif
#endif
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace lang {
namespace vm {

extern void (*gWindowResizeHook)(void *ctx);
extern void *gWindowResizeHookCtx;

// ---- StdoutWriteState lifecycle audit ----
// One ring plus a live-set covers every allocation and free of a stdout
// resume state. The shutdown-side deletes validate liveness before freeing:
// an already-freed (or never-allocated) pointer reaching a teardown registry
// is skipped and reported instead of aborting the process inside libmalloc,
// and the ring is flushed beside the crash dumps so the double-free path
// can be attributed after the fact.
struct StdoutStateAuditEvent {
  void *st;
  const char *site;
  unsigned seq;
  char op;
};
static std::mutex g_stdoutStateAuditMutex;
static StdoutStateAuditEvent g_stdoutStateAuditRing[128];
static unsigned g_stdoutStateAuditSeq = 0;
static unsigned g_stdoutStateAuditCount = 0;
static std::unordered_map<void *, unsigned> g_stdoutStateAuditLive;

void StdoutStateAuditAlloc(void *st, const char *site) {
  std::lock_guard<std::mutex> lock(g_stdoutStateAuditMutex);
  g_stdoutStateAuditSeq += 1;
  g_stdoutStateAuditLive[st] = g_stdoutStateAuditSeq;
  auto &ev = g_stdoutStateAuditRing[g_stdoutStateAuditSeq % 128];
  ev.st = st;
  ev.site = site;
  ev.seq = g_stdoutStateAuditSeq;
  ev.op = 'A';
  g_stdoutStateAuditCount += 1;
}

void StdoutStateAuditFree(void *st, const char *site) {
  std::lock_guard<std::mutex> lock(g_stdoutStateAuditMutex);
  g_stdoutStateAuditSeq += 1;
  g_stdoutStateAuditLive.erase(st);
  auto &ev = g_stdoutStateAuditRing[g_stdoutStateAuditSeq % 128];
  ev.st = st;
  ev.site = site;
  ev.seq = g_stdoutStateAuditSeq;
  ev.op = 'F';
  g_stdoutStateAuditCount += 1;
}

bool StdoutStateAuditIsLive(void *st) {
  std::lock_guard<std::mutex> lock(g_stdoutStateAuditMutex);
  return g_stdoutStateAuditLive.count(st) > 0;
}

void StdoutStateAuditReportStale(void *st, const char *site) {
  std::fprintf(stderr, "[STALE-RESUME] st=%p skipped at %s (not live)\n", st, site);
  StdoutStateAuditFlush(site);
}

void StdoutStateAuditFlush(const char *why) {
  std::lock_guard<std::mutex> lock(g_stdoutStateAuditMutex);
  if (g_stdoutStateAuditCount == 0) {
    return;
  }
  // Land the ring beside the crash dumps (same dir resolution as the
  // crash writer: AL_CRASH_DUMP_DIR | TMPDIR | /tmp, leaf alang_crash).
  const char *base = std::getenv("AL_CRASH_DUMP_DIR");
  std::string dir;
  if (base != nullptr && base[0] != '\0') {
    dir = base;
  } else {
    const char *tmp = std::getenv("TMPDIR");
    if (tmp == nullptr || tmp[0] == '\0') {
      tmp = "/tmp";
    }
    dir = std::string(tmp);
    while (dir.size() > 1 && dir.back() == '/') {
      dir.pop_back();
    }
    dir += "/alang_crash";
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  char path[512];
  std::snprintf(path, sizeof(path), "%s/al_stdout_audit_%d.log", dir.c_str(), static_cast<int>(getpid()));
  FILE *f = std::fopen(path, "w");
  if (f == nullptr) {
    return;
  }
  std::fprintf(f, "why: %s\nseq: %u events: %u live: %zu\n", why, g_stdoutStateAuditSeq, g_stdoutStateAuditCount,
               g_stdoutStateAuditLive.size());
  unsigned start = g_stdoutStateAuditSeq >= 128u ? g_stdoutStateAuditSeq - 127u : 1u;
  for (unsigned i = start; i <= g_stdoutStateAuditSeq; i += 1) {
    const auto &ev = g_stdoutStateAuditRing[i % 128];
    std::fprintf(f, "%u %c st=%p site=%s\n", ev.seq, ev.op, ev.st, ev.site);
  }
  for (const auto &[st, seq] : g_stdoutStateAuditLive) {
    std::fprintf(f, "LIVE st=%p allocSeq=%u\n", st, seq);
  }
  std::fclose(f);
}

namespace {
// Strip a leading UTF-8 BOM (EF BB BF) from a fully assembled stdin string.
// Parent processes that pipe input through a UTF-8-encoded StreamWriter
// (e.g. .NET's StandardInput, which emits a preamble) prepend the BOM; the
// language should treat input identically regardless of whether it carries
// one. Used by the synchronous line reader (which assembles the stream bytes
// before stripping) and by the POSIX event-loop callback (whose read returns
// the whole stream for regular-file and single-write pipe inputs). The
// WINDOWS event-loop callback must instead use VM::StripStdinBomCrossChunk:
// a byte-mode pipe ReadFile can complete with only part of the buffered data,
// delivering the 3-byte BOM split across two chunks that a single-string
// prefix test cannot reassemble.
inline void StripStdinBom(std::string &s) {
  if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
      static_cast<unsigned char>(s[2]) == 0xBF) {
    s.erase(0, 3);
  }
}

#ifdef _WIN32
// Forward a consumed WINDOW_BUFFER_SIZE_EVENT console record to the
// registered hook. No hook registered (or no module bridges it): the event
// is dropped, matching the enable-gated semantics of every other signal.
static void NotifyConsoleWindowResized() {
  if (gWindowResizeHook != nullptr) {
    gWindowResizeHook(gWindowResizeHookCtx);
  }
}

// The VT escape sequence a given virtual key maps to in VT input mode (arrows,
// Home/End, Delete/Insert, Tab...), or null when the key carries no VT
// sequence. VT-convertible keys arrive as KEY_EVENT records with UnicodeChar==0
// but still produce character bytes through the conversion path, so they count
// as "character input" everywhere a character/no-character decision is made.
static const char *VtKeySequence(DWORD vk) {
  switch (vk) {
    case VK_UP:
      return "\x1b[A";
    case VK_DOWN:
      return "\x1b[B";
    case VK_RIGHT:
      return "\x1b[C";
    case VK_LEFT:
      return "\x1b[D";
    case VK_HOME:
      return "\x1b[H";
    case VK_END:
      return "\x1b[F";
    case VK_PRIOR:
      return "\x1b[5~";
    case VK_NEXT:
      return "\x1b[6~";
    case VK_DELETE:
      return "\x1b[3~";
    case VK_INSERT:
      return "\x1b[2~";
    case VK_TAB:
      // Shift+Tab carries no character and would otherwise be dropped; plain
      // Tab normally arrives as a '\t' character event instead. The shift state
      // is decided by the caller (DrainConsoleRecords), which only this
      // sequence's BackTab/plain-Tab split depends on.
      return "\t";
    default:
      return nullptr;
  }
}

// True when a pending console record would yield character bytes for the VT
// ReadFile path: a key-down with a character, or a VT-convertible special key.
// Non-producing records (key-up, focus, window, mouse) that merely keep the
// console signaled are drained so a later ReadFile cannot block behind them;
// the producing record, if any, is left in the queue for the ReadFile to pick
// up. Returns false when no producing record remains (ReadFile would block).
static bool HasCharInputOnConsole(HANDLE hConsole) {
  while (true) {
    DWORD numEvents = 0;
    if (!GetNumberOfConsoleInputEvents(hConsole, &numEvents) || numEvents == 0) {
      return false;
    }
    INPUT_RECORD rec;
    DWORD peeked = 0;
    if (!PeekConsoleInput(hConsole, &rec, 1, &peeked) || peeked != 1) {
      return false;
    }
    if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown) {
      const KEY_EVENT_RECORD &k = rec.Event.KeyEvent;
      if (k.uChar.UnicodeChar != 0 || VtKeySequence(k.wVirtualKeyCode) != nullptr) {
        return true;
      }
    }
    DWORD consumed = 0;
    if (!ReadConsoleInput(hConsole, &rec, 1, &consumed) || consumed != 1) {
      return false;
    }
    if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
      NotifyConsoleWindowResized();
    }
  }
}

// Consume pending console input records and push character-bearing key-downs.
// Non-character records (key-up, focus, mouse) are drained so the queue cannot
// stall behind them. read() is never used here: on a console it blocks whenever
// only non-character records are pending. Returns true when at least one
// producing record pushed character data - the record-vs-keystroke verdict
// the wake decision consumes (waking stdin waiters with nothing enqueued is
// the spurious-wake churn that starved the busy-path delivery).
static bool DrainConsoleRecords(VM *vm, HANDLE hConsole) {
  bool pushed = false;
  while (true) {
    DWORD numEvents = 0;
    if (!GetNumberOfConsoleInputEvents(hConsole, &numEvents) || numEvents == 0) {
      break;
    }
    INPUT_RECORD rec;
    DWORD numRead = 0;
    if (!ReadConsoleInput(hConsole, &rec, 1, &numRead) || numRead != 1) {
      break;
    }
    if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
      LOG_D << "DrainConsoleRecords: resize record consumed, hook=" << (gWindowResizeHook != nullptr);
      NotifyConsoleWindowResized();
      continue;
    }
    if (rec.EventType != KEY_EVENT || !rec.Event.KeyEvent.bKeyDown) {
      continue;
    }
    // In VT input mode, special keys (arrows, Home/End...) arrive as key
    // events with no character; translate them to the same escape sequences a
    // real terminal emits so the language's _ReadKey handles them uniformly.
    // The entry is marked as a key sequence: byte readers (readRaw) receive
    // it, line readers skip it, because a navigation key is not line text.
    if (rec.Event.KeyEvent.uChar.UnicodeChar == 0) {
      const char *seq = VtKeySequence(rec.Event.KeyEvent.wVirtualKeyCode);
      if (seq != nullptr) {
        if (rec.Event.KeyEvent.wVirtualKeyCode == VK_TAB && (rec.Event.KeyEvent.dwControlKeyState & SHIFT_PRESSED)) {
          seq = "\x1b[Z";
        }
        vm->PushInputKeySequence(std::string(seq));
        pushed = true;
      }
      continue;
    }
    wchar_t wbuf[2] = {rec.Event.KeyEvent.uChar.UnicodeChar, 0};
    int nw = 1;
    // Combine a surrogate pair (e.g. emoji) spanning two key records
    if (wbuf[0] >= 0xD800 && wbuf[0] <= 0xDBFF) {
      INPUT_RECORD nextRec;
      DWORD nextNum = 0;
      if (PeekConsoleInput(hConsole, &nextRec, 1, &nextNum) && nextNum >= 1 && nextRec.EventType == KEY_EVENT &&
          nextRec.Event.KeyEvent.bKeyDown && nextRec.Event.KeyEvent.uChar.UnicodeChar >= 0xDC00 &&
          nextRec.Event.KeyEvent.uChar.UnicodeChar <= 0xDFFF) {
        DWORD nextRead = 0;
        if (ReadConsoleInput(hConsole, &nextRec, 1, &nextRead) && nextRead == 1) {
          wbuf[1] = nextRec.Event.KeyEvent.uChar.UnicodeChar;
          nw = 2;
        }
      }
    }
    char mb[8];
    int len = WideCharToMultiByte(CP_UTF8, 0, wbuf, nw, mb, sizeof(mb), nullptr, nullptr);
    if (len > 0) {
      vm->PushInputQueue(std::string(mb, static_cast<size_t>(len)));
      pushed = true;
    }
  }
  return pushed;
}
#endif  // _WIN32
}  // namespace

#ifdef _WIN32
// VM context for the event-loop resize sweep below: set when the VM creates
// its event loop. The sweep uses it to run the same full console drain the
// stdin watcher uses, so producing key-down records are relocated into the VM
// input queue instead of staying at the console buffer head - where any
// record queued behind them (a WINDOW_BUFFER_SIZE_EVENT in particular) would
// never be reached while no stdin reader drains the buffer. Null when no VM
// owns the loop (unit-test bridges): the sweep then does nothing.
static VM *gResizeSweepVm = nullptr;

void SetResizeSweepVm(VM *vm) { gResizeSweepVm = vm; }

// Event-loop-side console sweep for the window-resize hook (armed into
// RunEventLoop by ApiSetWindowResizeHook when a module registered a hook).
// Runs even when no coroutine watches stdin - otherwise a
// WINDOW_BUFFER_SIZE_EVENT would sit in the console input buffer forever
// while coroutines park on signal waits. One-time setup first: the input
// source must exist and ask for resize records (ENABLE_WINDOW_INPUT is off
// by default, so without this the console never generates them at all). The
// sweep itself is the standard console drain: it fires the hook for each
// resize record, discards records the standard drains discard anyway (key-up,
// focus, menu, mouse), and relocates producing key-downs into the VM input
// queue - so a keystroke typed while nothing reads stdin still reaches the
// next stdin reader and can no longer block the resize record queued behind
// it at the buffer head.
void PollWindowResizeHook() {
  static bool consolePrepared = false;
  if (!consolePrepared) {
    consolePrepared = true;
    HANDLE h = static_cast<HANDLE>(GetConsoleInputSource());
    LOG_D << "PollWindowResizeHook: one-time setup, h=" << (h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD mode = 0;
      if (GetConsoleMode(h, &mode)) {
        SetConsoleMode(h, mode | ENABLE_WINDOW_INPUT);
      }
    }
  }
  if (gWindowResizeHook == nullptr || gResizeSweepVm == nullptr) {
    return;
  }
  HANDLE hConIn = static_cast<HANDLE>(GetConsoleInputSource());
  if (hConIn == INVALID_HANDLE_VALUE) {
    return;
  }
  LOG_D << "PollWindowResizeHook: sweeping conin";
  DrainConsoleRecords(gResizeSweepVm, hConIn);
  LOG_D << "PollWindowResizeHook: sweep done";
}
#endif  // _WIN32

// Cross-chunk stream-head UTF-8 BOM strip (see the declaration in vm.h and
// vm/stdin_bom.h for the state machine). Windows event-loop path only.
#ifdef _WIN32
void VM::StripStdinBomCrossChunk(std::string &chunk) { stdinBomState_.Strip(chunk); }
#endif  // _WIN32

// One-byte pushback for the synchronous stdin line reader (see
// VM::SyncReadLineKeepTerminator): after a line terminator, the byte that
// follows must stay unread when it is not the CR/LF pair partner -- it is
// the first byte of the NEXT line. The fd-0 byte consumers consult this
// slot before reading: ReadByte and the POSIX StdinReadyCallback drain it
// explicitly; on Windows the synchronous reader (SyncReadByte below) is
// the only fd-0 consumer in its context -- embedder-driven, where no
// coroutine ever parks on stdin, so no watcher can race it.
// (The slot itself lives in terminal.cc; access goes through
// Take/SetStdinSyncPushback.)

// Stdin ready callback for lang::EventLoop - reads available data and wakes all blocked coroutines
// On EOF, pushes empty string to signal EOF so coroutines can detect it. The
// sentinel is re-pushed on every firing (a closed pipe / exhausted file keeps
// firing), so coroutines that read again after EOF keep getting "" instead of
// hanging - matching the POSIX path.
static void StdinReadyCallback(void *vmCtx, int fd, uint32_t events) {
  auto *vm = static_cast<VM *>(vmCtx);
#ifdef _WIN32
  (void)fd;
  (void)events;
  // Use the actual fd-0 handle: with stdin redirected (`< file`), GetStdHandle
  // still returns the console while the fd is the file/pipe.
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  DWORD consoleMode = 0;
  // Record-vs-keystroke protocol: `produced` is the only wake license. The
  // console signals on ANY pending record (focus/pointer/key-up), so a
  // firing that enqueued nothing must leave the waiters' registration
  // intact - waking empty waiters is the spurious-wake churn that starved
  // the busy-path delivery (the delivery stayed on the fully-stalled pass
  // for exactly this reason).
  bool produced = false;
  if (hStdin != INVALID_HANDLE_VALUE && GetConsoleMode(hStdin, &consoleMode)) {
    // Real console. Two kinds:
    if ((consoleMode & ENABLE_VIRTUAL_TERMINAL_INPUT) != 0) {
      // VT input mode: raw UTF-8 bytes and VT sequences arrive on the input
      // pipe unparsed, so ReadFile gives clean bytes - draining console
      // records instead re-decodes each byte through the legacy console
      // codepage (e.g. cp1252) via ReadConsoleInputW, producing mojibake for
      // CJK input. Read single-shot: a second ReadFile would block waiting for
      // more data (the poll's WaitForSingleObject token was already consumed),
      // so never loop here. When not signalled (a spurious firing) read
      // nothing - never fall back to the record drain, which would mix the two
      // paths.
      const bool signaled = (WaitForSingleObject(hStdin, 0) == WAIT_OBJECT_0);
      // Only read character bytes when a pending record actually yields them.
      // WaitForSingleObject on a console handle signals on ANY pending record
      // (key-up, focus, window, mouse...), while ReadFile in VT mode returns
      // only character bytes; reading on a signal-only record would block the
      // scheduler. HasCharInputOnConsole drains the non-producing records so
      // ReadFile here sees only real character input.
      if (signaled && HasCharInputOnConsole(hStdin)) {
        char buf[256];
        DWORD n = 0;
        if (ReadFile(hStdin, buf, sizeof(buf), &n, nullptr) && n > 0) {
          std::string chunk(buf, static_cast<size_t>(n));
          vm->StripStdinBomCrossChunk(chunk);
          if (!chunk.empty()) {
            vm->PushInputQueue(std::move(chunk));
            produced = true;
          }
        }
      } else {
        LOG_D << "StdinReadyCallback: VT skip read (signal=" << (int)signaled << ", no character record)";
      }
    } else {
      // Drain input records (never read(); read() blocks whenever only
      // non-character records are pending). The drain relocates producing
      // key-downs into the queue; non-key records are consumed silently -
      // only real keystrokes license the wake below.
      produced = DrainConsoleRecords(vm, hStdin);
    }
  } else if (hStdin != INVALID_HANDLE_VALUE && GetFileType(hStdin) == FILE_TYPE_PIPE) {
    // Piped stdin - either an ordinary redirect or a pseudo-console (ConPTY)
    // input pipe. ALL pipe I/O (PeekNamedPipe/ReadFile) runs on the dedicated
    // reader thread (StdinPipeReaderLoop, started by EnsureStdinWatcher): on
    // a pseudo-console input pipe BOTH calls block while the conhost parser
    // is mid-conversion - a trailing CR batch holds the pipe until the next
    // keystroke arrives - and a block on the loop thread freezes the whole
    // scheduler. Pipe bytes reach the VM through inputQueue_, where the
    // reader pushes them (each push posts a wake callback); the reader drains
    // pending CONIN$ records before its own chunk, so the parser's bytes -
    // won from the shared input pipe earlier in the stream - queue first.
    // Here the loop thread only drains records that landed after the reader's
    // own drain (console APIs never block) and wakes parked readers below.
    HANDLE hConIn = static_cast<HANDLE>(GetConsoleInputSource());
    DWORD conMode = 0;
    if (hConIn != INVALID_HANDLE_VALUE && hConIn != hStdin && GetConsoleMode(hConIn, &conMode)) {
      DWORD pending = 0;
      LOG_D << "StdinReadyCallback: CONIN-Q enter";
      BOOL qOk = GetNumberOfConsoleInputEvents(hConIn, &pending);
      LOG_D << "StdinReadyCallback: CONIN-Q exit ok=" << (int)qOk << " pending=" << pending;
      if (qOk && pending > 0) {
        produced = DrainConsoleRecords(vm, hConIn);
      }
    }
  } else if (hStdin != INVALID_HANDLE_VALUE) {
    // Non-pipe, non-console handle (regular file redirection, NUL, ...): read
    // directly - such handles never block and report EOF via ok&&n==0.
    char buf[256];
    DWORD n = 0;
    BOOL ok = ReadFile(hStdin, buf, sizeof(buf), &n, nullptr);
    if (ok && n > 0) {
      std::string chunk(buf, static_cast<size_t>(n));
      vm->StripStdinBomCrossChunk(chunk);
      if (!chunk.empty()) {
        vm->PushInputQueue(std::move(chunk));
        produced = true;
      }
    } else {
      // EOF (n == 0) or read failure: sentinel + close marker so the
      // readers' kEof/void mapping engages. A prefix still held at EOF
      // is real data - emit it before the sentinel. The sentinel is a
      // delivery: it licenses the wake like real data does.
      std::string pending;
      if (vm->FlushStdinBomPending(pending)) {
        vm->PushInputQueue(std::move(pending));
      }
      vm->PushInputQueue("");
      vm->MarkInputClosed();
      produced = true;
    }
  }
  // Wake the stdin waiters only when this firing enqueued something (data or
  // the EOF sentinel). A record-only firing (focus/pointer/key-up on CONIN$)
  // keeps the registration: the waiters stay parked, the next real keystroke
  // re-fires the watcher, and the busy-path rescan can poll the console
  // freely without churning empty wake/re-park cycles.
  if (produced) {
    for (auto *hf : vm->TakeStdinBlockedCoros()) {
      vm->CoroUnblock(hf, nullptr);
    }
  }
  lang::StopEventLoop(vm->GetEventLoop());
  return;
#endif
  // A pending synchronous-reader pushback byte belongs to the stream: drain
  // it into the queue before any direct fd read so it cannot be overtaken.
  int pushedBack = TakeStdinSyncPushback();
  if (pushedBack >= 0) {
    vm->PushInputQueue(std::string(1, static_cast<char>(pushedBack)));
  }
  char buf[256];
  int n = ::read(fd, buf, sizeof(buf));
  LOG_D << "StdinReadyCallback: read n=" << n << " inputClosed=" << vm->IsInputClosed()
        << " parkedWaiters=" << vm->CopyStdinBlockedCoros().size();
  if (n > 0) {
    std::string chunk(buf, static_cast<size_t>(n));
    // POSIX keeps the per-chunk strip: a regular-file redirect (`< file`,
    // tests/run.sh) and a single small pipe write return the whole stream in
    // one read(), so a complete BOM is always in the chunk. Only Windows
    // byte-mode pipes can deliver the BOM split across two reads (see
    // StripStdinBomCrossChunk), so that path uses the cross-chunk variant.
    StripStdinBom(chunk);
    vm->PushInputQueue(std::move(chunk));
  } else if (n == 0) {
    // EOF - push the empty sentinel so coroutines know stdin is closed, and
    // mark the close: the readers' kEof/void mapping keys off inputClosed_.
    if (vm->IsInputClosed()) {
      // Repeat EOF (e.g. stdin=/dev/null reports readable forever): the
      // sentinel is already queued and no further data can arrive. Detach
      // the watcher and return WITHOUT stopping the loop - stopping here
      // made RunEventLoop exit/re-enter on every firing, spamming the
      // scheduler and dropping one-shot timer deliveries (coroutine hangs).
      LOG_D << "StdinReadyCallback: repeat-EOF while closed, DETACH stdin watcher";
      vm->DetachStdinWatcher();
      return;
    }
    LOG_D << "StdinReadyCallback: EOF sentinel pushed, marking input closed";
    vm->PushInputQueue("");
    vm->MarkInputClosed();
  }
  // Wake all coroutines blocked on stdin - they'll re-check inputQueue_ on resume
  {
    auto waiters = vm->TakeStdinBlockedCoros();
    LOG_D << "StdinReadyCallback: waking " << waiters.size() << " parked stdin reader(s)";
    for (auto *hf : waiters) {
      vm->CoroUnblock(hf, nullptr);
    }
  }
  lang::StopEventLoop(vm->GetEventLoop());
}

// Stdout writable callback for lang::EventLoop - drives every coroutine
// parked on a full stdout buffer (cooperative stdout, see
// VM::WriteStdoutCooperative). The VM thread is here OUTSIDE any coroutine
// bytecode, so the parked write can drain synchronously right in the
// callback: no coroutine needs to run for the buffer to make progress. A
// writer whose remainder is fully written is unblocked (its instruction
// re-executes, sees the completed state, and releases ownership); one that
// hits EAGAIN again stays parked with its context untouched. Mirrors
// StdinReadyCallback: stop the loop so the blocking pump returns to the
// scheduler.
static void StdoutBackoffTimerCallback(void *vmCtx, int fd, uint32_t events);

static void StdoutWritableCallback(void *vmCtx, int fd, uint32_t events) {
  auto *vm = static_cast<VM *>(vmCtx);
  std::vector<HeapFrame *> drained;
  size_t drainedBytes = 0;
  vm->CompleteParkedStdoutWrites(&drained, &drainedBytes);
  for (auto *hf : drained) {
    // Acquire pairs with the release publish of the stdout park (and the
    // module API parks): the entry fields are dereferenced below.
    void *ctx = hf->coroNativeContext.load(std::memory_order_acquire);
    if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed) && ctx != nullptr) {
      // Unwrap like CoroUnblock does: the entry is deleted there and the
      // raw StdoutWriteState moves back to the coroutine.
      ctx = static_cast<CoroNativeContextEntry *>(ctx)->ctx;
    }
    if (ctx != nullptr) {
      // Track BEFORE the wake: in the parallel runtime the woken writer's
      // slice can start on a worker the moment CoroUnblock publishes the
      // context, consume the state through TakeStdoutResumeState, and free
      // it before this callback reaches its own tracking call - a tracking
      // entry added after that window holds a freed pointer, and the
      // shutdown sweep then reports it stale (teardown-stale-resume).
      vm->TrackPendingStdoutResumeState(static_cast<StdoutWriteState *>(ctx));
    }
    bool woke = vm->CoroUnblock(hf, ctx) == 0;
    if (!woke && ctx != nullptr) {
      // Rejected wake: the frame keeps its park wrapper, which owns the
      // state until the shutdown heap walk frees it through the registered
      // cleanup - drop the pre-wake tracking entry so the registry does not
      // double-own the state.
      vm->UntrackPendingStdoutResumeState(static_cast<StdoutWriteState *>(ctx));
    }
  }
  if (vm->StdoutWatchDismissIfIdle()) {
    // No parked writers remain: the watch (and the stdoutWatching_ flag) were
    // dropped under the park-decision lock. fd 1 is always writable on a
    // terminal, so a persistent watch would re-fire this callback on every
    // poll pass and keep the blocking pump from resting.
    if (!drained.empty()) {
      lang::StopEventLoop(vm->GetEventLoop());
    }
    return;
  }
  if (!drained.empty()) {
    // Completed writers were unblocked: hand control back to the scheduler.
    // A partial drain (EAGAIN mid-drain) keeps looping instead - the
    // level-triggered watch re-fires as the reader frees buffer space.
    lang::StopEventLoop(vm->GetEventLoop());
  }
  if (drainedBytes == 0 && !vm->CopyStdoutBlockedCoros().empty()) {
    // Zero progress: write() made no headway although the level-triggered
    // WRITE watch reports fd 1 writable (a tty keeps the line discipline's
    // low-water window free while the pty reader is stalled). Leaving the
    // watch armed re-fires this callback on every poll pass at full CPU.
    // Back off: drop the watch and retry on a one-shot timer instead.
    if (!vm->stdoutBackoffArmed_.exchange(true, std::memory_order_acq_rel)) {
      vm->StdoutWatchDismissForBackoff();
      lang::AddTimer(vm->GetEventLoop(), 25, StdoutBackoffTimerCallback, vm);
    }
  }
}

// Backoff retry for the stdout parked-writer watch (see the zero-progress
// branch in StdoutWritableCallback): runs on the event loop thread from a
// one-shot timer, re-arms the writability watch and re-drains. A still-
// stalled reader re-enters the backoff; a drained one resumes the writers.
static void StdoutBackoffTimerCallback(void *vmCtx, int fd, uint32_t events) {
  auto *vm = static_cast<VM *>(vmCtx);
  vm->stdoutBackoffArmed_.store(false, std::memory_order_release);
  vm->StdoutBackoffRearmAndDrain();
  StdoutWritableCallback(vmCtx, fd, events);
}

namespace {
// Length of the line terminator starting at `pos`: 1 for a bare \n or \r,
// 2 for a CR/LF pair (\r\n or \n\r -- a pair always stays together on one
// line), 0 when line[pos] is not a terminator. Single source of truth for
// the queue path (ConsumeInputQueueLine) and the synchronous reader
// (SyncReadLineKeepTerminator) so every path splits lines identically.
static size_t LineTerminatorLen(const std::string &line, size_t pos) {
  if (pos >= line.size()) {
    return 0;
  }
  char c = line[pos];
  if (c != '\n' && c != '\r') {
    return 0;
  }
  if (pos + 1 < line.size() && line[pos + 1] != c && (line[pos + 1] == '\n' || line[pos + 1] == '\r')) {
    return 2;
  }
  return 1;
}

// ASCII whitespace around a converted literal: the same set the int() and
// float() conversions tolerate around the value (" \t\n\r\f\v").
std::string TrimInputWhitespace(const std::string &line) {
  static const char *kWhitespace = " \t\n\r\f\v";
  const size_t begin = line.find_first_not_of(kWhitespace);
  if (begin == std::string::npos) {
    return std::string();
  }
  const size_t end = line.find_last_not_of(kWhitespace);
  return line.substr(begin, end - begin + 1);
}

}  // namespace

// Consume a line from the input queue.
//
// Stream entries (pipe and pseudo-terminal chunks, console keystrokes) are a
// byte stream: they are assembled until a line terminator shows up, so the
// writer's chunking never splits a line - a line reader waits for the rest of
// an unterminated line instead of returning a fragment. A feedInput() record
// of more than one character is one complete input unit by the embedder
// contract and ends the line it is appended to; a single-character feed is a
// keystroke fragment that stays on the line the following input continues.
// Key sequences carry no text and are dropped. An empty entry is the EOF
// sentinel: it ends the pending line, which is returned as the final
// unterminated line, and the sentinel stays queued so a subsequent read still
// sees EOF.
//
// Returns kBlock when no complete line is available: either nothing is queued
// (caller reads stdin directly / blocks), or only unterminated stream bytes
// were assembled and the stream is still open - those entries are restored
// (in order) so the next readLine() after more input resumes the same line
// instead of returning a fragment.
QueueLineResult VM::ConsumeInputQueueLine(std::string &out) {
  // inputQueue_ is guarded by stdinMutex_: feedInput may run on any worker
  // thread while StdinReadyCallback (main) and reader coros (any worker)
  // consume concurrently.
  std::lock_guard<std::mutex> stdinLock(stdinMutex_);
  return ConsumeInputQueueLineLocked(out);
}

// Core of ConsumeInputQueueLine with stdinMutex_ already held by the caller.
// The stdin parking sites use this form to make the drain decision and their
// waiter registration one atomic step against a concurrent push - performing
// them in separate critical sections leaves a window where bytes are queued
// after the drain but before the registration, and the pusher's waiter take
// (which ran in between) finds nobody to wake: the reader parks forever with
// data already queued.
QueueLineResult VM::ConsumeInputQueueLineLocked(std::string &out) {
  out.clear();
  std::string line;
  std::vector<InputChunk> consumed;
  bool hasTerminator = false;
  bool recordEnded = false;
  InputChunkKind tailKind = InputChunkKind::Stream;
  while (!inputQueue_.empty()) {
    if (inputQueue_.front().data.empty()) {
      // An empty entry is either the EOF sentinel (last entry, keep it for
      // the next read) or a feedInput("") marker (followed by more data -
      // consume it and continue to the next entry).
      bool onlyEmpty = true;
      for (auto it = inputQueue_.begin(); it != inputQueue_.end(); ++it) {
        if (!it->data.empty()) {
          onlyEmpty = false;
          break;
        }
      }
      if (onlyEmpty) {
        break;
      }
      inputQueue_.pop_front();
      continue;
    }
    if (inputQueue_.front().kind == InputChunkKind::KeySequence) {
      // A navigation key is not line text: drop it and keep assembling.
      inputQueue_.pop_front();
      continue;
    }
    InputChunk entry = inputQueue_.front();
    inputQueue_.pop_front();
    consumed.push_back(entry);
    line += entry.data;
    tailKind = entry.kind;
    if (entry.data.find('\n') != std::string::npos || entry.data.find('\r') != std::string::npos) {
      hasTerminator = true;
      break;
    }
    if (entry.kind == InputChunkKind::Record && entry.data.size() > 1) {
      recordEnded = true;
      break;
    }
  }
  bool eofPending = (inputClosed_ && inputQueue_.empty()) || (!inputQueue_.empty() && inputQueue_.front().data.empty());
  if (!hasTerminator && !recordEnded && !line.empty() && !eofPending && !inputClosed_) {
    // Only unterminated stream bytes were assembled and the stream is still
    // open: the line is not complete yet. Restore the entries (in order) and
    // let the caller block until more input or the EOF sentinel arrives.
    for (auto it = consumed.rbegin(); it != consumed.rend(); ++it) {
      inputQueue_.push_front(std::move(*it));
    }
    return QueueLineResult::kBlock;
  }
  if (!hasTerminator && line.empty() && (eofPending || inputClosed_)) {
    // Input stream closed and drained (feedInput(void) sets inputClosed_;
    // the readRaw/StdinReadyCallback EOF paths push the "" sentinel and
    // mark the close too). Callers map kEof to their EOF contract:
    // readLine/input -> void, typed >:x slots -> EOFError.
    return QueueLineResult::kEof;
  }
  if (!hasTerminator && line.empty()) {
    // Nothing queued at all: the caller should block (coroutine) or read
    // stdin directly (non-coroutine context).
    return QueueLineResult::kBlock;
  }
  size_t term = line.find_first_of("\r\n");
  if (term != std::string::npos) {
    size_t after = term + LineTerminatorLen(line, term);
    if (after < line.size()) {
      // The rest of the entry that carried the terminator stays queued with
      // its own kind, so the lines of a multi-line record stay records.
      inputQueue_.push_front(InputChunk{line.substr(after), tailKind});
    }
    line.erase(after);
  }
  if (line.empty() && eofPending) {
    // The queue held only the "" EOF sentinel: surface EOF to the caller
    // (readLine maps this to void) instead of an empty kLine line.
    return QueueLineResult::kEof;
  }
  out = std::move(line);
  return QueueLineResult::kLine;
}

// Atomically drain up to n bytes from inputQueue_ (parallel runtime: reader
// coros and feedInput live on different threads). Stops at the EOF sentinel
// (kept queued) and reports whether it was reached.
std::pair<std::string, bool> VM::DrainInputQueueBytes(size_t n) {
  std::lock_guard<std::mutex> stdinLock(stdinMutex_);
  return DrainInputQueueBytesLocked(n);
}

// Core of DrainInputQueueBytes with stdinMutex_ already held by the caller
// (see ConsumeInputQueueLineLocked for why the parking sites need this form).
std::pair<std::string, bool> VM::DrainInputQueueBytesLocked(size_t n) {
  std::string out;
  bool eofSeen = false;
  while (out.size() < n && !inputQueue_.empty()) {
    if (inputQueue_.front().data.empty()) {
      eofSeen = true;
      break;
    }
    std::string &bytes = inputQueue_.front().data;
    size_t take = std::min(n - out.size(), bytes.size());
    out.append(bytes, 0, take);
    if (take < bytes.size()) {
      bytes.erase(0, take);
    } else {
      inputQueue_.pop_front();
    }
  }
  if (eofSeen) {
    // Only surface EOF when the sentinel is the LAST entry (drained).
    for (const auto &e : inputQueue_) {
      if (!e.data.empty()) {
        eofSeen = false;
        break;
      }
    }
  }
  return {out, eofSeen};
}

// Read a line from input queue or stdin. The returned line KEEPS its
// terminator (readLine's contract); typed/consumers strip it themselves.
std::string VM::ReadInputLine() {
  std::string line;
  QueueLineResult qResult = ConsumeInputQueueLine(line);
  if (qResult == QueueLineResult::kLine) {
    return line;
  }
  if (qResult == QueueLineResult::kEof) {
    // Stream closed and drained: callers map the empty result to their EOF
    // contract (input() -> void, typed >:x slots -> EOFError).
    return std::string();
  }
  // kBlock fallback: blocking read for the non-coroutine caller (an
  // embedder without the mainCoro wrapper -- coroutine callers park in
  // their own intrinsic before reaching here; a coroutine with queued
  // single-character keystroke fragments also lands here and the reader
  // drains those fragments first). Do NOT replace this with std::getline:
  // its streambuf pre-reads PAST the line, and a following readRaw reads
  // the fd directly -- the buffered bytes would be lost (see
  // tests/io/test_stdin_mixing.al). Keep-terminator form; input() strips
  // the terminator itself.
  return SyncReadLineKeepTerminator();
}

// Byte read for the synchronous stdin line reader (VM::
// SyncReadLineKeepTerminator). POSIX: raw read() on fd 0 via ReadByte.
// Windows: VM::ReadByte is _getch() -- console-only -- and cannot read
// redirected pipes or files, so fd 0 is read through ReadFile instead: a
// console handle in line-input mode returns on Enter (canonical bytes, CRLF
// included), a pipe blocks until data arrives and reports a closed peer via
// a failed read (ERROR_BROKEN_PIPE), and a regular file never blocks and
// reports EOF via ok && n == 0.
static int SyncReadByte() {
  int pushed = TakeStdinSyncPushback();
  if (pushed >= 0) {
    return pushed;
  }
#if defined(_WIN32)
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  if (hStdin == INVALID_HANDLE_VALUE) {
    return -1;
  }
  char byte = 0;
  DWORD n = 0;
  if (!ReadFile(hStdin, &byte, 1, &n, nullptr) || n == 0) {
    return -1;
  }
  return static_cast<unsigned char>(byte);
#else
  return ReadByte();
#endif
}

// Synchronous stdin line read for contexts where event-driven waiting is
// unavailable or wrong: sync-safe stdin on every POSIX platform
// (StdinReadsSync -- kqueue accepts regular files and EOF-less char devices
// but never delivers their EOF edge on macOS) and the non-coroutine fallback
// on every platform (no scheduler to park into). The returned line KEEPS its
// terminator (\n, \r,
// or a \r\n / \n\r pair -- the same rule the queue path applies via
// LineTerminatorLen); "" means EOF with no bytes. Callers map emptiness to
// their own EOF contract (readLine/input -> void, typed >:x slots ->
// EOFError).
//
// FIFO: bytes already queued (feedInput) are consumed BEFORE stream bytes,
// so injected data is never overtaken by the file -- readRaw's sync branch
// follows the same rule. Empty queue entries are invisible wake tokens,
// never data (a single-character feedInput fragment drained here would
// otherwise strand in the queue forever while every read went straight to
// the file).
//
// BOM: only the stream-sourced bytes are BOM-stripped. A UTF-8 BOM belongs
// to the start of the stream -- exactly where the stream-sourced bytes
// begin -- and queue-sourced feedInput data is never stripped (the queue
// path never strips either). The event-loop callback strips at the same
// stream head across chunk boundaries (VM::StripStdinBomCrossChunk), so the
// semantics match this assembled-line strip.
std::string VM::SyncReadLineKeepTerminator() {
  std::string line;
  // Phase A: queued bytes first (feedInput data precedes stream bytes).
  // stdinMutex_-guarded: feedInput (any worker) and StdinReadyCallback (main)
  // push concurrently. Phase B must NOT hold the lock - it blocks on stream
  // reads and would stall every pusher.
  {
    std::lock_guard<std::mutex> stdinLock(stdinMutex_);
    while (!inputQueue_.empty()) {
      InputChunk entry = std::move(inputQueue_.front());
      inputQueue_.pop_front();
      if (entry.data.empty()) {
        continue;  // wake token / legacy EOF sentinel: reader-invisible
      }
      if (entry.kind == InputChunkKind::KeySequence) {
        continue;  // a navigation key is not line text
      }
      line += entry.data;
      size_t term = line.find_first_of("\r\n");
      if (term != std::string::npos) {
        size_t after = term + LineTerminatorLen(line, term);
        if (after < line.size()) {
          // Later lines stay queued, keeping the kind of the entry that
          // carried them.
          inputQueue_.push_front(InputChunk{line.substr(after), entry.kind});
        }
        line.erase(after);
        return line;
      }
      if (entry.kind == InputChunkKind::Record && entry.data.size() > 1) {
        return line;  // one multi-character feedInput() call is one complete input unit
      }
    }
  }
  // Phase B: top up from the stream byte-by-byte until a terminator or EOF.
  // A byte seen after a terminator that is not the CR/LF pair partner is
  // pushed back: it is the first byte of the NEXT line and must stay
  // unread for it (SyncReadByte consumes the pushback before any new read).
  std::string streamPart;
  while (true) {
    int c = SyncReadByte();
    if (c == -1) {
      break;
    }
    streamPart += static_cast<char>(c);
    if (c == '\n' || c == '\r') {
      int next = SyncReadByte();
      if (next == -1) {
        break;  // stream ended right after the terminator: nothing to push back
      }
      if (next != c && (next == '\n' || next == '\r')) {
        streamPart += static_cast<char>(next);  // CRLF / LFCR pair stays together
      } else {
        SetStdinSyncPushback(next);
      }
      break;
    }
  }
  StripStdinBom(streamPart);
  return line + streamPart;
}

// Parse one input line into the target slot of a `>:` read. When the target
// variable was declared with a basic type annotation (varTypes records the
// declared type for both `x : T` and `x : T = value` forms), the line parses
// as that type and a mismatching line raises ValueError: numeric and bool
// targets require the whole line to be one literal of that type (surrounding
// whitespace tolerated, trailing garbage rejected), a str target takes the
// line verbatim. Without a basic-type annotation (none at all, or a non-basic
// one) the line parses by content (quoted -> str, contains '.' -> float, else
// int) - the documented untyped `>:` behavior; a blank line keeps reading as
// end of input there, while an annotated target takes it as an ordinary line.
void VM::ParseTypedInputLine(std::string &line, ssize_t symIdx, Slot *slot) {
  ConstType targetType = End;
  if (symIdx >= 0 && E().frame_ != nullptr && E().frame_->code < codes_.size()) {
    const auto &varTypes = codes_[E().frame_->code].varTypes;
    if (static_cast<size_t>(symIdx) < varTypes.size()) {
      targetType = varTypes[static_cast<size_t>(symIdx)];
    }
  }
  if (targetType == ConstType_str) {
    // The raw line, no quote handling: an annotated str target takes the
    // line verbatim, quotes included; a blank line reads as the empty str.
    *slot = Slot::String(MakeDataString(std::move(line)));
    return;
  }
  if (targetType == ConstType_float) {
    const std::string body = TrimInputWhitespace(line);
    double value = 0.0;
    size_t consumed = 0;
    bool ok = false;
    try {
      value = std::stod(body, &consumed);
      ok = consumed == body.size();
    } catch (std::invalid_argument &) {
      ok = false;
    } catch (std::out_of_range &) {
      throw ValueError("out of range as float type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    if (!ok) {
      throw ValueError("invalid input for float type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    *slot = Slot::Float(value);
    return;
  }
  if (targetType == ConstType_int) {
    const std::string body = TrimInputWhitespace(line);
    int64_t value = 0;
    size_t consumed = 0;
    bool ok = false;
    try {
      value = ParseInt64Literal(body, 0, &consumed);
      ok = consumed == body.size();
    } catch (std::invalid_argument &) {
      ok = false;
    } catch (std::out_of_range &) {
      throw ValueError("out of range as int type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    if (!ok) {
      throw ValueError("invalid input for int type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    *slot = Slot::Int(value);
    return;
  }
  if (targetType == ConstType_bool) {
    const std::string body = TrimInputWhitespace(line);
    if (body == "true" || body == "false") {
      *slot = Slot::Bool(body == "true");
      return;
    }
    throw ValueError("invalid input for bool type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  if (line.empty()) {
    // Untyped (or non-basic-annotated) target: a blank line has no content
    // to infer from and keeps the existing end-of-input contract.
    throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                   GetCurrentColStart(), GetCurrentColLen());
  }
  if ((line.front() == '\'' && line.back() == '\'') || (line.front() == '\"' && line.back() == '\"')) {
    *slot = Slot::String(MakeDataString(line.substr(1, line.size() - 2)));
  } else if (line.find('.') != std::string::npos) {
    try {
      *slot = Slot::Float(std::stod(line));
    } catch (std::invalid_argument &) {
      throw ValueError("invalid input for float type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    } catch (std::out_of_range &) {
      throw ValueError("out of range as float type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
  } else {
    try {
      *slot = Slot::Int(ParseInt64Literal(line));
    } catch (std::invalid_argument &) {
      throw ValueError("invalid input for int type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    } catch (std::out_of_range &) {
      throw ValueError("out of range as int type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
  }
}

// Input from standard input stream.
void VM::InstStdCin(ssize_t offset) {
  auto *slot = &LocalVars()[offset];

  // Get input. In coroutine context a complete line must be queued - consume
  // one via the shared helper, which restores terminator-less keystroke
  // fragments and reports kBlock so this coroutine blocks until more input
  // (or EOF) arrives instead of parsing an unterminated fragment.
  std::string str;
  bool lineSeen = false;
  if (E().currentCoro_ != nullptr) {
    QueueLineResult queueResult = ConsumeInputQueueLine(str);
    if (queueResult == QueueLineResult::kBlock) {
      // Coroutine context: no data available - CoroBlock regardless of epoll support
      bool inputClosed = false;
      {
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        inputClosed = inputClosed_;
      }
      if (inputClosed) {
        // Stream closed (feedInput(void) / real stdin EOF): the typed slot
        // read fails explicitly with the reserved EOFError -- the same
        // exception Python's int(input()) surfaces at EOF. Empty input is
        // NOT silently coerced into the slot.
        throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
#if !defined(_WIN32)
      // Sync-safe stdin: read synchronously BEFORE any event
      // registration (see StdinReadsSync -- the event path never
      // delivers EOF for vnodes / EOF-less char devices on macOS).
      // Hoisted out of the event-loop
      // guard below so the sync read does not depend on an event loop
      // existing -- readLine/input/readRaw check StdinReadsSync
      // outside their guards too.
      if (StdinReadsSync()) {
        std::string line = ReadInputLine();
        if (line.empty()) {
          // Zero bytes (EOF with nothing read, or a drained closed stream):
          // the typed slot read fails explicitly with the reserved EOFError
          // -- the same exception Python's int(input()) surfaces at EOF.
          // Empty input is NOT silently coerced into the slot.
          throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
        }
        // input() strips the line terminator on every other path (the
        // intrinsic strips explicitly; the queue path hands typed-parse
        // a terminator-kept line, stripped by the shared tail below) --
        // strip here too or the strict numeric parse would reject "42\n"
        // on redirected Linux stdin.
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
          line.pop_back();
        }
        ParseTypedInputLine(line, offset, slot);
        return;
      }
#endif
      // Register the stdin watcher for real stdin events (tty / pipe /
      // socket; regular files were handled above). Posted to the main loop:
      // parks run on worker threads in the parallel runtime.
      EnsureStdinWatcher();
      // Arm the teardown flush before the coro becomes CAS-wakeable (see
      // the readLine park above for the ordering contract).
      E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
      bool park = false;
      bool reClosed = false;
      {
        // Decide and register in ONE stdinMutex_ critical section (the same
        // lost-wakeup window as the readLine/readRaw/input parks): re-run
        // the line consume under the registration lock so a push landing
        // after the kBlock above is consumed here instead of stranding this
        // reader on a park with data already queued.
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        std::string reLine;
        QueueLineResult reResult = ConsumeInputQueueLineLocked(reLine);
        if (reResult == QueueLineResult::kBlock) {
          if (inputClosed_) {
            // Closed with only keystroke fragments pending: EOF contract.
            reClosed = true;
          } else {
            // WAITING mark inside the lock BEFORE registration (same
            // no-rejected-wake contract as the other stdin parks).
            E().currentCoro_->ForceState(CORO_WAITING);
            stdinBlockedCoros_.push_back(E().currentCoro_);
            park = true;
          }
        } else {
          // kLine hands the line over (a blank line arrives empty); kEof
          // hands nothing - the shared mapping below turns a lineless empty
          // read into EOFError while a consumed blank line reaches the
          // typed parse.
          lineSeen = reResult == QueueLineResult::kLine;
          str = std::move(reLine);
        }
      }
      if (reClosed) {
        throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
      if (park) {
        E().currentCoro_->retryPc = E().frame_->pc - 1;
        E().coroYieldRequested_ = true;
        E().frame_->pc--;  // Rewind PC so this instruction re-dispatches on resume
        E().ip_ = E().frame_->instsBase + E().frame_->pc;
        return;
      }
      // kLine/kEof from the re-check: fall through to the shared parse /
      // EOF mapping below.
    } else {
      // kLine hands the line over (a blank line arrives empty); kEof hands
      // nothing - the shared mapping below tells them apart.
      lineSeen = queueResult == QueueLineResult::kLine;
    }
  } else {
    str = ReadInputLine();
  }
  CHECK_IF_NULL(slot);
  // Every source hands typed-parse a terminator-kept line (the queue helper
  // and the sync reader both follow readLine's keep-terminator contract):
  // strip it so the strict numeric parse and the annotated str target see
  // the bare line. A stripped terminator marks a really consumed blank line,
  // not end of input.
  while (!str.empty() && (str.back() == '\n' || str.back() == '\r')) {
    str.pop_back();
    lineSeen = true;
  }
  if (str.empty() && !lineSeen) {
    // Empty read without a consumed line boundary (kEof / zero stream
    // bytes): end of input - the reserved EOFError, never a coerced value.
    // A really consumed blank line (kLine / a stripped terminator) reaches
    // the typed parse below: annotated targets take it as a line (str ->
    // "", numeric -> ValueError), unannotated targets keep raising
    // EOFError there.
    throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                   GetCurrentColStart(), GetCurrentColLen());
  }
  ParseTypedInputLine(str, offset, slot);
}

bool VM::StdoutOwnershipWait() {
  HeapFrame *me = E().currentCoro_;
  if (me == nullptr || eventLoop_ == nullptr) {
    return false;
  }
  // Ownership acquire is a compare-exchange on stdoutWriteOwner_ (atomic):
  // a plain check-then-store here let two workers both observe a free stream
  // and both take ownership (same-millisecond "owner take prev=0" twice),
  // producing two concurrent writers and corrupted output.
  HeapFrame *cur = stdoutWriteOwner_.load(std::memory_order_acquire);
  if (cur == me) {
    // Resumed park: ownership is retained across an EAGAIN park.
    return false;
  }
  if (cur == nullptr && stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
    return false;
  }
  if (mnParallel_ && E().nestedNativeDepth_ == 0 && me != mainCoro_) {
    // Worker coroutine waiting for stdout ownership: FIFO lock waiter + park.
    // Register as a waiter FIRST and re-try the acquire before parking - the
    // add-then-retry closes the lost-wakeup window where the owner releases
    // between the ownership check and the waiter registration (the release
    // would wake an empty FIFO and this coroutine would strand forever).
    AddStdoutLockWaiter(me);
    cur = nullptr;
    if (stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
      EraseStdoutLockWaiter(me);
      return false;
    }
    LOG_D << "stdout lockwait hf=" << (void *)me << " owner=" << (void *)cur;
    CoroBlock(me);
    // No rewind here: CoroBlock saved retryPc (the call instruction) and the
    // slice continues unwinding - the caller's park check rewinds the pc
    // exactly once (the same single-rewind contract as the EAGAIN park
    // path). A rewind here as well landed the resume on the argument-push
    // instruction, re-pushing the call's argument: the re-executed call
    // then read the stale argument where the intrinsic slot belongs
    // ("invalid intrinsic" on a coroutine loop println whose slice broke
    // across the ownership wait). The parked slots ride the frame swap and
    // the re-dispatched call consumes them.
    return true;
  }
  if (E().nestedNativeDepth_ > 0) {
    // Nested context (a callback running inside a native call): parking here
    // would overwrite the outer native call's pending wait slot, so this wait
    // cannot yield to the scheduler. The owner still has to make progress,
    // and when it is parked on a full output buffer its wakeup is an fd event
    // that only an event-loop pass delivers. That pass must run on this very
    // thread, so the wait pumps the loop itself. The stdout-writable callback
    // then drains the parked write synchronously (no coroutine bytecode runs,
    // so no nested-context rule can be violated) and unblocks the owner,
    // which releases ownership once the scheduler reaches it again - or as
    // soon as the acquire below observes the release, because the drain
    // already finished the write that was holding it.
    while (true) {
      cur = stdoutWriteOwner_.load(std::memory_order_acquire);
      if (cur == me) {
        break;
      }
      if (cur == nullptr && stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
        break;
      }
      if (!CopyStdoutBlockedCoros().empty()) {
        lang::RunEventLoop(eventLoop_);
        LangEventLoopProcessPosts(eventLoop_);
        LangEventLoopFireExpiredTimers(eventLoop_);
      } else {
        // Owner holds the stream but is not parked on the buffer; it can
        // only be mid-write on this same thread's call stack, which means
        // the ownership check cannot change until that returns - a defensive
        // pause keeps this from spinning hot in that impossible-by-construction
        // state, and the watchdog still bounds the wait.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    return false;
  }
  // Single-thread fallback (main coroutine without parallel workers): park as
  // a FIFO waiter like the worker path - ReleaseStdoutOwnership wakes us.
  AddStdoutLockWaiter(me);
  cur = nullptr;
  if (stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
    EraseStdoutLockWaiter(me);
    return false;
  }
  CoroBlock(me);
  // No rewind here either (same contract as the worker path above): the
  // park sites own the single rewind - InstStdCout for the instruction
  // form, the intrinsic epilogue for print/println.
  return true;
}

// Output to standard output stream.
void VM::InstStdCout(ssize_t offset) {
  (void)offset;
  // Serialize cooperative stdout writes: another coroutine may own an
  // in-flight write (possibly parked mid-string on a full output buffer).
  // Park until it releases ownership; the instruction re-executes on wake
  // and the value slot is taken fresh from the stack. The legacy path
  // (no coroutine scheduling / no event loop) never parks and needs no
  // ownership, so gate the check on the same condition the cooperative
  // writer uses.
  if (StdoutOwnershipWait()) {
    // Parked waiting for ownership: rewind the pc so the resume
    // re-dispatches THIS instruction. The value slot stays on the stack
    // (it is read after the ownership check on the re-execution). The
    // rewind lives HERE, not inside StdoutOwnershipWait: the intrinsic
    // callers park through the same helper but their epilogue owns the
    // rewind, and a rewind in both places double-fired onto the argument
    // push.
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;
    return;
  }
  StdoutWriteState *st = TakeStdoutResumeState();
  if (st == nullptr) {
    if (CurrentStack().Size() < 1) {
      throw RuntimeError("no slot left, can not output by stdout.", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    const auto &slot = CurrentStack().Back();
    st = new StdoutWriteState();
    StdoutStateAuditAlloc(st, "stdcout");
    st->data = ToString(slot);
    CurrentStack().PopBack();
  }
  LOG_D << "std out value: " << (st->off > 0 ? "<resumed>" : st->data) << ", remaining=" << (st->data.size() - st->off);
  if (WriteStdoutCooperative(st)) {
    StdoutStateAuditFree(st, "stdcout-complete");
    delete st;
  } else {
    // Parked on a full buffer: rewind PC so the StdCout instruction
    // re-dispatches on resume (mirroring the intrinsic and native-call
    // CoroBlock rewinds). Without the rewind the resume anchors at
    // E().frame_->pc, which the dispatch loop already advanced past this
    // instruction - the parked instruction is skipped, the write's
    // remainder (stashed in coroNativeContext) is never written, and
    // the stdout ownership is never released. The dispatch loop's
    // E().coroYieldRequested_ check exits it before E().ip_ advances further,
    // so the anchor is the only correction needed here.
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;
  }
  // Else: the coroutine parked on a full buffer; st is owned by its
  // coroNativeContext until the write completes after a writability wake.
}

StdoutWriteState *VM::TakeStdoutResumeState() {
  if (E().currentCoro_ == nullptr || E().currentCoro_->coroNativeContext.load(std::memory_order_relaxed) == nullptr) {
    return nullptr;
  }
  auto *st = static_cast<StdoutWriteState *>(E().currentCoro_->coroNativeContext.load(std::memory_order_relaxed));
  E().currentCoro_->coroNativeContext.store(nullptr, std::memory_order_relaxed);
  // The writer actually resumed: ownership of the state moved from the
  // drain-callback registry to this instruction (which deletes it on the
  // completion paths). Drop the shutdown tracking entry - otherwise the
  // later teardown free would double-delete a state this resume owns.
  UntrackPendingStdoutResumeState(st);
  // Set by RunCoroSlice when resuming a WAITING coroutine; a stdout park
  // resumes into THIS instruction, which consumed the context itself, so
  // the flag must not leak into a later native call's resumeContext.
  E().currentCoro_->coroResumingNative = false;
  // The coro is no longer parked on the buffer: drop its registry entry.
  // The writability watch dismisses only when the registry empties, and a
  // resumed writer that completes via its own re-dispatch never runs the
  // drain callback's erase - without this, a cancelled/faulted writer that
  // resumed and never re-parked would leave a stale entry behind and keep
  // the (level-triggered, always-writable pty) watch spinning forever.
  // Re-parks re-add under the same lock.
  EraseStdoutBlockedCoro(E().currentCoro_);
  return st;
}

bool VM::WriteStdoutCooperative(StdoutWriteState *st) {
  // Output quota (--max-output-bytes): count bytes the run pushes to fd 1;
  // exceeding throws the catchable budget error (kind "output"). eprint
  // (stderr) is not counted: diagnostics never consume the program-output
  // budget. Checked at the cooperative writer's single choke point so both
  // the <: instruction and print/println share one counter.
  if (maxOutputBytes_.load(std::memory_order_relaxed) > 0) {
    const size_t remaining = st->data.size() - st->off;
    const int64_t projected = outputBytesWritten_.load(std::memory_order_relaxed) + static_cast<int64_t>(remaining);
    if (projected > maxOutputBytes_.load(std::memory_order_relaxed)) {
      EmitEvent("budget_exceeded", "{\"kind\":\"output\",\"limit\":" + std::to_string(MaxOutputBytes()) +
                                     ",\"observed\":" + std::to_string(projected) + ",\"file\":\"" +
                                     JsonEscape(GetCurrentFileName()) +
                                     "\",\"line\":" + std::to_string(GetCurrentLineno()) + "}");
      throw BudgetExceededError("output budget exhausted (--max-output-bytes)", GetCurrentFileName(),
                                GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), "output");
    }
    outputBytesWritten_.store(projected, std::memory_order_relaxed);
  }
  // Parallel runtime uses the SAME cooperative park machinery as legacy:
  // worker coroutines take ownership, park on EAGAIN (CoroBlock is
  // thread-agnostic) and are woken by StdoutWritableCallback on the main
  // thread's event loop. Cross-thread safety comes from stdoutStateMutex_
  // guarding the owner/blocked/waiter bookkeeping; the actual byte writes
  // stay serialized by the ownership protocol (single in-flight writer).
#if defined(_WIN32)
  std::cout << st->data.substr(st->off) << std::flush;
  st->off = st->data.size();
  // Mirrors the POSIX completion paths: the fast write never parks, so the
  // ownership taken in StdoutOwnershipWait must be released here or the next
  // coroutine's print parks forever on a dead owner (exit-handler deadlock).
  ReleaseStdoutOwnership(E().currentCoro_);
  return true;
#else
  if (E().currentCoro_ == nullptr || eventLoop_ == nullptr || E().nestedNativeDepth_ > 0) {
    // Legacy context (no coroutine scheduling / no event loop): block like
    // the old implementation, but retry on EAGAIN with a sleep instead of
    // busy-spinning (fd 1 may already be non-blocking from an earlier park).
    // Also used in a nested native invocation: parking here would overwrite
    // the outer native call's pending wait slot, so the write blocks (the
    // terminal drains the buffer and the write completes) instead of parking.
    while (st->off < st->data.size()) {
      ssize_t n = ::write(1, st->data.data() + st->off, st->data.size() - st->off);
      if (n > 0) {
        st->off += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        continue;
      }
      std::cout.setstate(std::ios_base::badbit);
      break;
    }
    // A coroutine resumed from a cooperative park re-enters here while it
    // still owns the stream (ownership is held across the park). Whatever
    // happens above, that ownership must not outlive this write: the
    // cooperative completion paths release it below, so this path must too.
    ReleaseStdoutOwnership(E().currentCoro_);
    return true;
  }

  if (!stdoutNonblocking_) {
    int flags = fcntl(1, F_GETFL);
    if (flags != -1) {
      fcntl(1, F_SETFL, flags | O_NONBLOCK);
    }
    // Mark done even on failure: retrying fcntl on every print is waste and
    // the blocking fallback above handles a refused flip correctly.
    stdoutNonblocking_ = true;
  }

  // Ownership was already acquired by StdoutOwnershipWait (compare-exchange
  // on stdoutWriteOwner_) before this call: a resumed park re-enters with its
  // retained ownership, a fresh writer with a freshly claimed one. Held across
  // EAGAIN parks so the resumed remainder cannot be preceded by another
  // coroutine's write at a moved cursor; released on every completion path
  // below.

  while (st->off < st->data.size()) {
    ssize_t n = ::write(1, st->data.data() + st->off, st->data.size() - st->off);
    if (n > 0) {
      st->off += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      // Full output buffer (paused terminal / slow pty reader). Park the
      // coroutine instead of freezing the VM thread: store the remaining
      // bytes in the coroutine's native context (shutdown-safe wrapper, as
      // with native-module I/O), watch fd 1 for writability and yield to
      // the scheduler. The instruction re-executes on wake and continues
      // from st->off without duplicating output. Ownership is retained
      // across the park; no other coroutine's write can interleave.
      auto *entry = new CoroNativeContextEntry();
      entry->ctx = st;
      entry->ownerApi = nullptr;  // VM-internal park: the cleanup uses no module api
      entry->cleanup = [](LangModuleApi *api, const LangParkInfo *info) {
        (void)api;
        // The park's teardown owner: validate against the lifecycle audit
        // before freeing - a state already freed on another path must not
        // abort the process here (same contract as the shutdown sweep).
        void *ctx = info->ctx;
        if (!StdoutStateAuditIsLive(ctx)) {
          StdoutStateAuditReportStale(ctx, "park-cleanup");
          return;
        }
        StdoutStateAuditFree(ctx, "park-cleanup");
        delete static_cast<StdoutWriteState *>(ctx);
      };
      // Release publish (same contract as the module API parks): a wake or
      // teardown reader that observes the entry pointer must also observe
      // the field writes above.
      E().currentCoro_->coroNativeContext.store(entry, std::memory_order_release);
      E().currentCoro_->coroNativeContextWrapped.store(true, std::memory_order_relaxed);
      LOG_D << "stdout park hf=" << (void *)E().currentCoro_ << " off=" << st->off << " size=" << st->data.size();
      // Register + watch-need decision must be atomic against the drain
      // callback's dismiss (StdoutWatchDismissIfIdle, same mutex): the park
      // either sees the watch alive (the dismiss then observes this writer
      // and keeps it) or claims the registration itself - never both skipped.
      bool ensureWatch = false;
      {
        std::lock_guard<std::mutex> lock(stdoutStateMutex_);
        stdoutBlockedCoros_.push_back(E().currentCoro_);
        ensureWatch = eventLoop_ != nullptr && !IsStdoutWatching();
      }
      if (ensureWatch) {
        EnsureStdoutWatcher();
      }
      CoroBlock(E().currentCoro_);
      return false;
    }
    // Genuine write error (e.g. EPIPE): drop the remainder and surface it
    // the way the old std::cout error state did.
    std::cout.setstate(std::ios_base::badbit);
    ReleaseStdoutOwnership(E().currentCoro_);
    return true;
  }
  ReleaseStdoutOwnership(E().currentCoro_);
  return true;
#endif  // _WIN32
}

void VM::EraseStdoutBlockedCoro(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  for (size_t i = 0; i < stdoutBlockedCoros_.size(); ++i) {
    if (stdoutBlockedCoros_[i] == hf) {
      stdoutBlockedCoros_.erase(stdoutBlockedCoros_.begin() + static_cast<long>(i));
      return;
    }
  }
}

std::string VM::StdoutWatchDumpLine() {
  bool watching = IsStdoutWatching();
  bool registered = eventLoop_ != nullptr && lang::HasWatcherFd(eventLoop_, STDOUT_FILENO);
  size_t parked = CopyStdoutBlockedCoros().size();
  std::string line = "  stdout watch: flag=" + std::to_string((int)watching) +
                     " registered=" + std::to_string((int)registered) + " parkedWriters=" + std::to_string(parked);
  if (parked > 0 && !registered) {
    line += "  <-- STRANDED: writer parked with no fd-1 watch";
  }
  return line;
}

// Drain the parked stdout writers synchronously. The stdout-writable event
// fired, so the buffer has room: pushing the remaining bytes here keeps the
// write cooperative (no other coroutine's output can interleave - the owner
// keeps ownership across the park) without having to run any coroutine
// bytecode. Bytecode inside this callback would re-enter the scheduler's
// nested-context rules (any CoroBlock from a resumed writer would trip the
// nested-native guard), which is exactly what this drain avoids.
void VM::CompleteParkedStdoutWrites(std::vector<HeapFrame *> *drained, size_t *bytesWritten) {
  // Non-destructive snapshot under the state lock: writers that park while
  // this drain runs stay in the live list for the next writability event, and
  // a writer whose remainder does not fully fit (EAGAIN mid-drain) KEEPS its
  // registry entry so the next callback re-drains it. (A swap-out snapshot
  // silently dropped both classes and stranded the writers forever.)
  auto blockedSnapshot = CopyStdoutBlockedCoros();
  size_t written = 0;
  LOG_D << "stdout drain begin snapshot=" << blockedSnapshot.size();
  for (auto *hf : blockedSnapshot) {
    // Acquire pairs with the release publish of the stdout park: entry fields
    // are dereferenced below.
    void *ctx = hf->coroNativeContext.load(std::memory_order_acquire);
    if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed) && ctx != nullptr) {
      ctx = static_cast<CoroNativeContextEntry *>(ctx)->ctx;
    }
    auto *st = static_cast<StdoutWriteState *>(ctx);
    if (st == nullptr) {
      continue;
    }
    LOG_D << "stdout drain hf=" << (void *)hf << " off=" << st->off << " size=" << st->data.size();
    while (st->off < st->data.size()) {
#ifdef _WIN32
      // MSVC has no POSIX write/STDOUT_FILENO; _write on the stdout handle
      // keeps the parked-writer drain functional on the Windows backend too.
      ssize_t n = _write(_fileno(stdout), st->data.data() + st->off, static_cast<unsigned>(st->data.size() - st->off));
#else
      ssize_t n = ::write(STDOUT_FILENO, st->data.data() + st->off, st->data.size() - st->off);
#endif
      if (n > 0) {
        st->off += static_cast<size_t>(n);
        written += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      break;  // EAGAIN: still no room; the watcher re-fires when there is
    }
    LOG_D << "stdout drain hf=" << (void *)hf << " endOff=" << st->off << " complete=" << (st->off >= st->data.size());
    if (st->off >= st->data.size()) {
      // The parked writer always owns the stream (ownership is held across
      // the park). Its write is now complete and the scheduler will not
      // reach it while a nested waiter is pumping the loop, so release the
      // ownership here: FIFO lock waiters are unblocked and the waiting
      // nested writer observes the free stream on its next check.
      ReleaseStdoutOwnership(hf);
      EraseStdoutBlockedCoro(hf);
      drained->push_back(hf);
    }
  }
  if (bytesWritten != nullptr) {
    *bytesWritten = written;
  }
}

// Shutdown flush for the cooperative stdout writer (see vm.h). Every exit
// shape goes through here: ~VM covers normal completion, EmergencyReleaseAll
// covers exit()/unhandled faults. The blocking restore must happen before
// the process ends - after it, the kernel discards the un-transferred tail.
void VM::RestoreStdoutAtExit() {
  std::vector<HeapFrame *> blocked;
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    blocked = stdoutBlockedCoros_;
  }
  if (blocked.empty() && !stdoutNonblocking_) {
    return;
  }
#if defined(_WIN32)
  // Cooperative stdout parking and the O_NONBLOCK flip live in the POSIX arm
  // of the writer only, so on Windows fd 1 stays blocking for the whole
  // process lifetime: blocked is empty and the flag is false. Nothing to
  // drain or restore here.
  stdoutNonblocking_ = false;
  ClearStdoutBlockedCoros();
#else
  // Flip fd 1 back to blocking BEFORE the final drain: the flush below then
  // behaves like the legacy blocking writer (moves what the reader accepts,
  // waits otherwise), and the flag restore itself is what makes the kernel
  // transfer a just-completed nonblocking write's outq remainder - without
  // it, an immediate process exit drops those bytes (pty case).
  if (stdoutNonblocking_) {
    int flags = fcntl(STDOUT_FILENO, F_GETFL);
    if (flags != -1) {
      fcntl(STDOUT_FILENO, F_SETFL, flags & ~O_NONBLOCK);
    }
    stdoutNonblocking_ = false;
  }
  for (auto *hf : blocked) {
    // Acquire pairs with the release publish of the stdout park: entry fields
    // are dereferenced below.
    void *ctx = hf->coroNativeContext.load(std::memory_order_acquire);
    if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed) && ctx != nullptr) {
      ctx = static_cast<CoroNativeContextEntry *>(ctx)->ctx;
    }
    auto *st = static_cast<StdoutWriteState *>(ctx);
    if (st == nullptr) {
      continue;
    }
    while (st->off < st->data.size()) {
      ssize_t n = ::write(STDOUT_FILENO, st->data.data() + st->off, st->data.size() - st->off);
      if (n > 0) {
        st->off += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      break;  // reader gone (EIO/EPIPE) or permanent failure: drop the rest
    }
    ReleaseStdoutOwnership(hf);
  }
  ClearStdoutBlockedCoros();
#endif
}

// Hand stdout write ownership to the next waiter (FIFO). Called when the
// owner's write fully completes (or aborts on a write error) - never on an
// EAGAIN park, where the owner keeps the stream across the park. The woken
// waiter re-executes its print instruction, which now passes the ownership
// check and writes uncontended.
void VM::WakeNextStdoutWaiter() {
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  // Hand the release wake to the first waiter whose wake is actually
  // ACCEPTED. A cancelled/faulted waiter can still sit at the queue front
  // (its death teardown races this release): CoroUnblock rejects such a
  // target, and ignoring the rejection would consume the wake on a dead
  // waiter and strand every waiter behind it in WAITING forever. Pop
  // rejected entries and keep walking; a live waiter takes the stream.
  while (!stdoutLockWaiters_.empty()) {
    HeapFrame *waiter = stdoutLockWaiters_.front();
    stdoutLockWaiters_.erase(stdoutLockWaiters_.begin());
    // Wake with the waiter's OWN pending context: a waiter may still carry
    // its (already fully drained) stdout write state in coroNativeContext -
    // the drain completed its write and it re-parked as an ownership waiter
    // before the re-executed instruction could consume the context. A
    // nullptr wake would be rejected as a foreign wait (pending != nullptr)
    // and strand the coroutine in WAITING forever.
    // Acquire pairs with the release publish of the stdout park (and the
    // module API parks): the entry fields are dereferenced below.
    void *pending = waiter->coroNativeContext.load(std::memory_order_acquire);
    if (pending != nullptr && waiter->coroNativeContextWrapped.load(std::memory_order_relaxed)) {
      pending = static_cast<CoroNativeContextEntry *>(pending)->ctx;
    }
    if (CoroUnblock(waiter, pending) == 0) {
      return;
    }
  }
}

// Release stdout write ownership iff hf currently owns it (compare-exchange).
// The conditional release is load-bearing: a resumed writer whose remainder
// was already drained by the writability callback runs its cleanup AFTER the
// callback released ownership and a waiter took the stream - an unconditional
// store would clear the NEW owner's claim and let a third coroutine interleave.
bool VM::ReleaseStdoutOwnership(HeapFrame *hf) {
  if (hf == nullptr) {
    return false;
  }
  HeapFrame *expected = hf;
  if (!stdoutWriteOwner_.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel)) {
    return false;
  }
  LOG_D << "stdout owner release prev=" << (void *)hf << " waiters=" << stdoutLockWaiters_.size();
  WakeNextStdoutWaiter();
  return true;
}

// Remove self from the FIFO waiter queue when a late acquire succeeded after
// registering (the add-then-retry window in StdoutOwnershipWait).
void VM::EraseStdoutLockWaiter(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  for (size_t i = 0; i < stdoutLockWaiters_.size(); ++i) {
    if (stdoutLockWaiters_[i] == hf) {
      stdoutLockWaiters_.erase(stdoutLockWaiters_.begin() + static_cast<long>(i));
      return;
    }
  }
}

// Register the stdin watcher on the event loop. MUST run on the event loop's
// own (main) thread: WatchFd mutates the loop's fd set, and park sites run on
// worker threads in the parallel runtime - hence the PostCallback indirection
// in EnsureStdinWatcher.
void VM::RegisterStdinWatcherOnLoop() {
  if (eventLoop_ == nullptr) {
    return;
  }
  // Self-heal against flag/registration desync: the skip is legitimate only
  // when BOTH the flag is set AND the fd is actually present in the loop's
  // watcher vector. The discard-corruption-class adjacent-state write desynced the
  // flag (set) from the registration (lost) and every subsequent
  // EnsureStdinWatcher silently skipped - the input delivery died for the
  // rest of the process (the wheel-stall freeze). Re-register when the fd is
  // missing; WatchFd rebinds idempotently.
  const bool flagUp = stdinWatching_.load(std::memory_order_acquire);
  const bool fdPresent = LangEventLoopHasWatcherFd(eventLoop_, STDIN_FILENO);
  // Sync the loop's externally-owned marker with the reader thread state
  // BEFORE the registration lands: with the dedicated pipe reader running,
  // the loop's stdin poll must never PeekNamedPipe the pipe (a
  // pseudo-console input pipe blocks the call on the loop thread).
#ifdef _WIN32
  lang::SetStdinPipeExternal(eventLoop_, stdinPipeReaderStarted_.load(std::memory_order_acquire));
#else
  lang::SetStdinPipeExternal(eventLoop_, false);
#endif
  if (flagUp && fdPresent) {
    return;
  }
  int ret = lang::WatchFd(eventLoop_, STDIN_FILENO, lang::kEventRead, StdinReadyCallback, this);
  LOG_D << "RegisterStdinWatcherOnLoop: WatchFd(stdin) ret=" << ret << " (flagUp=" << flagUp
        << " fdPresent=" << fdPresent << " selfHeal=" << (flagUp && !fdPresent) << ")";
  stdinWatching_.store(ret == 0, std::memory_order_release);
}

// Thread-safe stdin watcher registration: parks happen on arbitrary worker
// threads, so the actual WatchFd is posted to the main loop. Level-triggered
// readiness re-fires for bytes already buffered when the watch lands.
void VM::EnsureStdinWatcher() {
#ifdef _WIN32
  // Pipe stdin (ordinary redirect or ConPTY input pipe): spin up the
  // dedicated reader thread first - it owns ALL blocking pipe I/O; the loop
  // thread must never issue a pipe query (see StdinPipeReaderLoop). No-op
  // for console / regular-file stdin.
  StartStdinPipeReader();
#endif
  if (eventLoop_ == nullptr || stdinWatching_.load(std::memory_order_acquire)) {
    return;
  }
  lang::PostCallback(eventLoop_, [](void *ctx) { static_cast<VM *>(ctx)->RegisterStdinWatcherOnLoop(); }, this);
}

#ifdef _WIN32
// Dedicated pipe-stdin reader (see the member comment in vm.h). The ONLY
// thread that issues blocking pipe I/O on fd 0: PeekNamedPipe/ReadFile on a
// pseudo-console input pipe block while the conhost parser is mid-conversion
// (a trailing CR batch holds the pipe until the next keystroke arrives), and
// such a block on the event-loop thread freezes the whole scheduler. This
// thread has no such constraint - a blocking ReadFile here is exactly the
// right wait for the pipe's own channel.
//
// Delivery under a pseudo-console: conhost and this process share the input
// pipe read end, so each byte lands on exactly one channel - either this
// reader's ReadFile (raw bytes) or the parser's conversion into CONIN$
// records. Both channels funnel into inputQueue_:
//  * pipe chunk -> records drained first, then the chunk pushed, then a
//    posted wake (PostCallback also wakes the loop itself on Windows);
//  * EOF -> final record drain, BOM flush, "" sentinel, MarkInputClosed,
//    then the same posted wake: a reader that consumed the last chunk and
//    parked again before the write end closed finds the sentinel through
//    that wake, and without it it would never run again.
// The loop thread's stdin callback drains records that land after this
// thread's own drain (the parser may finish converting a batch it already
// won at any time) and wakes parked readers; console queries never block.
static void PostStdinReaderWake(VM *vm) {
  // The wake runs on the loop thread (PostCallback also wakes the loop
  // itself on Windows). If no loop exists yet, queued entries stay visible
  // to every consumer's pre-park re-check.
  if (vm->GetEventLoop() == nullptr) {
    return;
  }
  lang::PostCallback(
    vm->GetEventLoop(),
    [](void *ctx) {
      auto *v = static_cast<VM *>(ctx);
      for (auto *hf : v->TakeStdinBlockedCoros()) {
        v->CoroUnblock(hf, nullptr);
      }
      lang::StopEventLoop(v->GetEventLoop());
    },
    vm);
}

void VM::StdinPipeReaderLoop(VM *vm, HANDLE hStdin) {
  char buf[4096];
  // Service thread: an escaping exception has no ALang frame to surface
  // through and would terminate the process silently - report and stop hard.
  try {
    for (;;) {
      if (vm->stdinPipeReaderStop_.load(std::memory_order_acquire)) {
        return;
      }
      DWORD n = 0;
      BOOL ok = ReadFile(hStdin, buf, sizeof(buf), &n, nullptr);
      if (vm->stdinPipeReaderStop_.load(std::memory_order_acquire)) {
        // CancelIoEx abort at VM teardown: no EOF bookkeeping - the VM is
        // dying and its members must not be touched beyond the stop check.
        return;
      }
      // Records won by the parser before this read are earlier stream data:
      // drain them before pushing the chunk (and before the EOF sentinel).
      HANDLE hConIn = static_cast<HANDLE>(GetConsoleInputSource());
      if (hConIn != INVALID_HANDLE_VALUE && hConIn != hStdin) {
        DrainConsoleRecords(vm, hConIn);
      }
      if (!ok || n == 0) {
        // EOF (write end closed): ReadFile has already delivered every byte
        // buffered before the close, in order. A held BOM prefix is real
        // data (the stream cannot continue to decide the BOM) - emit it
        // before the EOF sentinel.
        std::string pending;
        if (vm->FlushStdinBomPending(pending)) {
          vm->PushInputQueue(std::move(pending));
        }
        vm->PushInputQueue("");
        vm->MarkInputClosed();
        PostStdinReaderWake(vm);
        break;
      }
      std::string chunk(buf, n);
      vm->StripStdinBomCrossChunk(chunk);
      if (!chunk.empty()) {
        vm->PushInputQueue(std::move(chunk));
      }
      PostStdinReaderWake(vm);
    }
  } catch (const std::exception &e) {
    std::fprintf(stderr, "[FATAL] stdin reader thread exception: %s\n", e.what());
    std::_Exit(EXIT_FAILURE);
  } catch (...) {
    std::fprintf(stderr, "[FATAL] stdin reader thread unknown exception\n");
    std::_Exit(EXIT_FAILURE);
  }
}

void VM::StartStdinPipeReader() {
  if (stdinPipeReaderStarted_.load(std::memory_order_acquire)) {
    return;
  }
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  if (hStdin == INVALID_HANDLE_VALUE || GetFileType(hStdin) != FILE_TYPE_PIPE) {
    // Console / regular-file / NUL stdin: loop-thread reads there never
    // block, the existing paths stay authoritative.
    return;
  }
  bool expected = false;
  if (!stdinPipeReaderStarted_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
    return;
  }
  stdinPipeReaderStop_.store(false, std::memory_order_release);
  stdinPipeReader_ = std::thread(StdinPipeReaderLoop, this, hStdin);
  LOG_D << "StartStdinPipeReader: reader thread started (pipe stdin)";
}

void VM::StopStdinPipeReader() {
  if (!stdinPipeReaderStarted_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  // The loop's stdin poll may touch the pipe again (nothing competes with it
  // once the reader is gone).
  if (eventLoop_ != nullptr) {
    lang::SetStdinPipeExternal(eventLoop_, false);
  }
  stdinPipeReaderStop_.store(true, std::memory_order_release);
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  if (hStdin != INVALID_HANDLE_VALUE) {
    // Break the reader's blocking ReadFile; it sees the stop flag and exits
    // without EOF bookkeeping.
    CancelIoEx(hStdin, nullptr);
  }
  if (stdinPipeReader_.joinable()) {
    stdinPipeReader_.join();
  }
  stdinPipeReader_ = {};
  LOG_D << "StopStdinPipeReader: reader thread joined";
}
#endif  // _WIN32

// Register the stdout writability watcher (main loop thread only - see
// RegisterStdinWatcherOnLoop). Registered lazily from the first EAGAIN park
// and unregistered again once the last parked writer drains: fd 1 is always
// writable on a terminal, so a persistent watch would re-fire the callback
// on every poll pass and never let the blocking pump rest.
void VM::RegisterStdoutWatcherOnLoop() {
  if (eventLoop_ == nullptr || stdoutBackoffArmed_.load(std::memory_order_acquire)) {
    return;
  }
  // The watcher table is the source of truth, not the flag: a raced dismiss
  // can leave the flag set while the registration is gone (a nested pump on
  // a worker thread runs posted callbacks mid-callback, so the dismissal's
  // UnwatchFd can strip a just-registered watch). Resync the hint on a
  // surviving registration and (re)register when the table is empty.
  if (lang::HasWatcherFd(eventLoop_, STDOUT_FILENO)) {
    SetStdoutWatching(true);
    return;
  }
  int ret = lang::WatchFd(eventLoop_, STDOUT_FILENO, lang::kEventWrite, StdoutWritableCallback, this);
  if (ret != 0) {
    // A parked writer waits for this watch; losing the registration would
    // strand it (no timer, no sweep covers a bare fd watch). Fail loudly.
    LOG_E << "RegisterStdoutWatcherOnLoop: WatchFd(stdout) failed ret=" << ret;
  }
  SetStdoutWatching(ret == 0);
}

bool VM::StdoutWatchDismissIfIdle() {
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    if (!stdoutBlockedCoros_.empty()) {
      return false;
    }
    stdoutWatching_.store(false, std::memory_order_release);
  }
  // Unwatch OUTSIDE stdoutStateMutex_: UnwatchFd waits for concurrent event
  // dispatches to end (WaitForDispatchIdle), and a worker dispatch can block
  // on this very mutex (the park path) - holding it here would invert the
  // lock order and deadlock. The flip is already published; a park after it
  // sees watching==false and posts a fresh registration.
  if (eventLoop_ != nullptr) {
    lang::UnwatchFd(eventLoop_, STDOUT_FILENO);
  }
  // Re-check under the state lock: a writer can park in the window between
  // the flag flip and the UnwatchFd above, and its registration post can run
  // concurrently on a worker thread's nested pump - the UnwatchFd then strips
  // that fresh registration while the flag reads true, stranding the writer
  // forever (every later park would skip posting). Re-arm from the actual
  // watcher table: keep a registration that survived the race, re-post when
  // absent, and report not-idle so the caller keeps the pump running until
  // the re-registration lands.
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  if (stdoutBlockedCoros_.empty()) {
    return true;
  }
  EnsureStdoutWatcher();
  // Resync the hint with the table: a registration that survived the race
  // keeps the watch live even though the flip above cleared the flag.
  SetStdoutWatching(lang::HasWatcherFd(eventLoop_, STDOUT_FILENO));
  return false;
}

// Backoff variant of StdoutWatchDismissIfIdle: drops the watch while
// writers remain parked - the zero-progress retry timer owns the wakeup
// until it observes progress (a tty whose pty reader stalled reports the
// WRITE filter ready while write() makes no headway, so a persistent watch
// would re-fire on every poll pass at full CPU). Same lock ordering as the
// idle dismiss: the flag flips under the state lock, the UnwatchFd runs
// outside it. Event loop thread only.
void VM::StdoutWatchDismissForBackoff() {
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutWatching_.store(false, std::memory_order_release);
  }
  if (eventLoop_ != nullptr) {
    lang::UnwatchFd(eventLoop_, STDOUT_FILENO);
  }
}

// Timer-thread side of the stdout zero-progress backoff: re-arm the
// writability watch; the static timer callback then re-drains.
void VM::StdoutBackoffRearmAndDrain() { RegisterStdoutWatcherOnLoop(); }

// Thread-safe stdout watcher registration: parks happen on arbitrary worker
// threads, so the actual WatchFd is posted to the main loop. Level-triggered
// writability re-fires for as long as the writer stays parked.
void VM::EnsureStdoutWatcher() {
  if (eventLoop_ == nullptr || lang::HasWatcherFd(eventLoop_, STDOUT_FILENO)) {
    return;
  }
  lang::PostCallback(eventLoop_, [](void *ctx) { static_cast<VM *>(ctx)->RegisterStdoutWatcherOnLoop(); }, this);
}

void VM::DetachStdinWatcher() {
  LOG_D << "DetachStdinWatcher: removing stdin watcher";
  if (eventLoop_ != nullptr) {
    lang::UnwatchFd(eventLoop_, STDIN_FILENO);
  }
  stdinWatching_.store(false, std::memory_order_release);
}

}  // namespace vm
}  // namespace lang
