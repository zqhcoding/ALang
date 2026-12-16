// Terminal raw-mode state and restore bodies, extracted verbatim from vm.cc
// (see terminal.h for the module contract). The state is file-local: the
// interactive stdin instructions reach it only through the declared API.

#include "terminal.h"

#include "common/logger.h"

#include <atomic>
#include <cerrno>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#include <conio.h>
#include <io.h>

#include "vm/event_loop.h"
#else
#include <signal.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace lang {
namespace vm {

namespace {

// Pushback byte for the synchronous stdin reader (see terminal.h). Owned
// here; vm.cc reaches it through Take/SetStdinSyncPushback.
int g_stdinSyncPushback = -1;

#if !defined(_WIN32)
struct termios g_oldTio;
std::atomic<bool> g_rawMode{false};
bool g_oldTioValid = false;

// Block SIGTTOU for the scope of a tcsetattr call. POSIX mandates that if
// SIGTTOU is blocked (or ignored), tcsetattr proceeds normally even when
// the calling process is in a background process group (e.g. under `timeout`
// which puts the child in a new process group). Without this, tcsetattr
// triggers SIGTTOU which stops the process - it appears to hang until the
// timeout kills it. The RAII guard restores the original mask on destruction.
class SigTtouBlock {
 public:
  SigTtouBlock() {
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTTOU);
    pthread_sigmask(SIG_BLOCK, &mask, &oldMask_);
  }
  ~SigTtouBlock() { pthread_sigmask(SIG_SETMASK, &oldMask_, nullptr); }

 private:
  sigset_t oldMask_{};
};

// atexit restore so a crash or explicit exit() between setRawMode(true) and
// setRawMode(false) does not leave the terminal permanently in raw mode.
// TCSANOW, never TCSAFLUSH: the flush variants wait for the tty's output to
// drain before applying the change, and a stalled reader on the master side
// (a pty harness that stopped reading, a full terminal scrollback) never
// drains it - the restore would block forever and the process would hang in
// its teardown or crash handler. The same reasoning drives DisableRaw and
// EnableRaw below.
void AtExitRestoreTerm() {
  if (g_rawMode && g_oldTioValid) {
    SigTtouBlock block;
    tcsetattr(STDIN_FILENO, TCSANOW, &g_oldTio);
    g_rawMode = false;
  }
}

#else   // _WIN32
static HANDLE g_hConsole = INVALID_HANDLE_VALUE;
static DWORD g_oldConsoleMode = 0;
std::atomic<bool> g_rawMode{false};
bool g_consoleModeValid = false;

// Forward declaration: AtExitRestoreConsole references the handler.
BOOL WINAPI RawConsoleCtrlHandler(DWORD ctrlType);

// atexit restore so a crash or explicit exit() between setRawMode(true) and
// setRawMode(false) does not leave the console permanently in raw mode.
void AtExitRestoreConsole() {
  if (g_rawMode && g_consoleModeValid && g_hConsole != INVALID_HANDLE_VALUE) {
    SetConsoleMode(g_hConsole, g_oldConsoleMode & ~ENABLE_VIRTUAL_TERMINAL_INPUT);
    g_rawMode = false;
  }
  SetConsoleCtrlHandler(RawConsoleCtrlHandler, FALSE);
}

// While raw mode is on, swallow console control events (a physical Ctrl+C /
// Ctrl+Break keypress, an external GenerateConsoleCtrlEvent, or a ^C byte the
// pseudo-console translates into a CTRL_C_EVENT) so the process can never be
// terminated mid-raw-mode with the console left in a broken state. The
// keystroke itself is delivered as a byte (0x03) through the console input
// buffer / pty once EnableRaw clears ENABLE_PROCESSED_INPUT below - this
// mirrors the POSIX build, which clears ISIG so the same byte reaches
// readRaw instead of raising a signal. Returning FALSE for events while NOT
// in raw mode lets the default handling (terminate) apply as usual.
BOOL WINAPI RawConsoleCtrlHandler(DWORD ctrlType) {
  (void)ctrlType;
  return g_rawMode ? TRUE : FALSE;
}
#endif  // !_WIN32

}  // namespace

int TakeStdinSyncPushback() {
  if (g_stdinSyncPushback < 0) {
    return -1;
  }
  int c = g_stdinSyncPushback;
  g_stdinSyncPushback = -1;
  return c;
}

void SetStdinSyncPushback(int c) { g_stdinSyncPushback = c; }

#if !defined(_WIN32)

void EnableRaw() {
  // Skip on non-tty stdin (pipes, /dev/null, CI environments). tcgetattr
  // fails on such fds; without this guard g_rawMode would be set true while
  // no raw attributes were applied, and DisableRaw would tcsetattr with a
  // zero-initialized g_oldTio - harmless on most systems but can trigger
  // SIGTTOU or EINVAL on some platforms.
  if (!isatty(STDIN_FILENO)) {
    return;
  }
  // Block SIGTTOU so tcsetattr succeeds even from a background process group
  // (e.g. when ALang is run under `timeout`, which creates a new process
  // group, or from a test harness that backgrounded the child). Without this
  // the kernel sends SIGTTOU which stops the process before the raw
  // attributes are applied.
  SigTtouBlock sigBlock;
  if (!g_rawMode) {
    // Cooked -> raw transition: capture the baseline exactly once so
    // DisableRaw can always hand back the true pre-raw state. Register the
    // atexit handler on the first successful capture so a crash or exit()
    // between EnableRaw and DisableRaw still restores the terminal.
    if (tcgetattr(STDIN_FILENO, &g_oldTio) == 0) {
      g_oldTioValid = true;
      std::atexit(AtExitRestoreTerm);
    } else {
      return;
    }
  }
  // Re-apply the raw attributes on EVERY call. Termios is shared state other
  // processes may rewrite (shells / job control), so an "already raw" early
  // return would let external clobbers stick permanently. setRawMode(true)
  // means "make/keep input raw" - an enforced invariant, not a one-shot move.
  termios cur;
  if (tcgetattr(STDIN_FILENO, &cur) == 0) {
    // Clear the cfmakeraw input-translation flags so bytes arrive exactly as
    // the keyboard sent them: without this the line discipline rewrites the
    // Enter key's CR (0x0d) to LF (0x0a) via ICRNL (and mangles flow-control
    // / parity bytes via the rest of the set), so a raw-mode reader sees
    // Ctrl+J instead of Enter and TUI input handling breaks.
    // Clear ISIG along with ICANON|ECHO so Ctrl-C/Ctrl-Z/Ctrl-\ are delivered
    // as raw bytes (0x03/0x1a/0x1c) to readRaw instead of raising
    // SIGINT/SIGTSTP/SIGQUIT. Without this, Ctrl-C during an agent turn (raw
    // mode on, no SIGINT handler installed) terminates the process instead of
    // letting interrupt.Request() cancel the turn; the ALang layer
    // interprets 0x03 as a turn interrupt. Mirrors the Windows build below.
    termios raw = cur;
    raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    // IEXTEN must go too (cfmakeraw clears it): with IEXTEN still on, the
    // line discipline consumes ^V (VLNEXT - swallowing the byte AND turning
    // the NEXT byte into a literal) and ^O (VDISCARD - toggling output
    // discard), so POSIX raw-mode readers never see Ctrl+V at all (issue:
    // downstream TUI paste-by-keyboard silently dead). VREPRINT/VWERASE die
    // with ICANON; the ISIG group is already cleared above.
    raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    // TCSANOW: apply immediately (see AtExitRestoreTerm - the drain-waiting
    // variants block forever under a stalled master-side reader). The
    // flush-on-entry of the old TCSAFLUSH is kept as an explicit
    // non-blocking input discard afterwards.
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) {
      return;
    }
    tcflush(STDIN_FILENO, TCIFLUSH);
  } else {
    return;
  }
  g_rawMode = true;
}

void DisableRaw() {
  if (!g_rawMode) {
    return;
  }
  if (g_oldTioValid) {
    SigTtouBlock sigBlock;
    // TCSANOW: the drain-waiting variants block the restore (and therefore
    // the whole exit path) while the master-side reader stalls (see
    // AtExitRestoreTerm).
    tcsetattr(STDIN_FILENO, TCSANOW, &g_oldTio);
  }
  g_rawMode = false;
}

int ReadByte() {
  int pushed = TakeStdinSyncPushback();
  if (pushed >= 0) {
    // Consume the synchronous reader's pushed-back byte first: it was
    // already read from the fd and belongs to the front of the stream.
    return pushed;
  }
  LOG_V << "ReadByte: enter (blocking std read)";
  unsigned char c;
  // The synchronous branch serves regular files and EOF-delivering char
  // devices - reads return immediately for them (the unbounded stdin shapes,
  // tty and pipe, take the event-loop park path instead). EINTR from a
  // handled signal retries: a spurious -1 here would end a mid-line read.
  // No native wait point: this TU must stay linkable without the scheduler
  // (the ut harness), and the shapes reaching it are bounded.
  int n = 0;
  do {
    n = static_cast<int>(read(STDIN_FILENO, &c, 1));
  } while (n < 0 && errno == EINTR);
  return n <= 0 ? -1 : static_cast<int>(c);
}

// True when stdin reads must bypass the event loop and read synchronously.
// Two descriptor classes qualify:
//   - Regular files: event-driven waiting is meaningless for them and
//     actively broken on macOS -- kqueue ACCEPTS the vnode registration but
//     delivers only the initial "readable" edge; the EOF/state change after
//     the buffered data is consumed never arrives (the coroutine parked in
//     kevent() forever; see the readRaw/readLine/input/InstStdCin sync
//     branches). Linux reaches the same sync path because epoll rejects
//     regular files outright.
//   - Non-tty character devices (/dev/null, /dev/zero, ...): kqueue accepts
//     the char-device registration too, but such descriptors can never
//     deliver an EOF edge, so the event path parks forever (`al prog.al <
//     /dev/null` -- a common nohup/CI shape). A plain blocking read returns
//     EOF (or data) immediately for them, matching cat semantics. A tty
//     (S_ISCHR + isatty) keeps the event path to support per-key
//     interactive input and setRawMode.
// Windows keeps its event path (WSAPoll skips STDIN, PollStdinOnce handles
// console/pipe/disk handles and delivers data AND the EOF sentinel).
// Cached: fd 0's type cannot change for the lifetime of the process.
bool StdinReadsSync() {
  static bool cached = false;
  static bool syncSafe = false;
  if (!cached) {
    struct stat st;
    syncSafe =
      ::fstat(STDIN_FILENO, &st) == 0 && (S_ISREG(st.st_mode) || (S_ISCHR(st.st_mode) && !isatty(STDIN_FILENO)));
    cached = true;
  }
  return syncSafe;
}

#else  // _WIN32

void *GetConsoleInputSource() {
  HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
  DWORD mode = 0;
  if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
    return h;
  }
  return LangEventLoopGetConIn();
}

void EnableRaw() {
  if (!g_rawMode) {
    // Cooked -> raw transition: capture the baseline exactly once so
    // DisableRaw can always hand back the true pre-raw state.
    g_hConsole = static_cast<HANDLE>(GetConsoleInputSource());
    if (g_hConsole != INVALID_HANDLE_VALUE && !GetConsoleMode(g_hConsole, &g_oldConsoleMode)) {
      g_hConsole = INVALID_HANDLE_VALUE;
    }
    if (g_hConsole != INVALID_HANDLE_VALUE) {
      g_consoleModeValid = true;
      SetConsoleCtrlHandler(RawConsoleCtrlHandler, TRUE);
      std::atexit(AtExitRestoreConsole);
    } else {
      return;
    }
  }
  // Re-apply the raw bits on EVERY call. The console input mode is shared
  // kernel state that any attached process may rewrite at any time (children
  // we spawn via popen reset it during their startup), so an "already raw"
  // early-return would let external clobbers stick permanently. With this,
  // setRawMode(true) means "make/keep input raw" - an enforced invariant,
  // not a one-shot transition. Mirrors the POSIX build above.
  bool applied = false;
  if (g_hConsole != INVALID_HANDLE_VALUE) {
    // Clear ENABLE_PROCESSED_INPUT along with line/echo/quick-edit so Ctrl+C
    // is delivered as byte 0x03 in the console input buffer instead of
    // raising a CTRL_C_EVENT (which, with the default handler, terminates
    // the process before the ALang layer can interrupt the turn and
    // restore the console). Mirrors the POSIX ISIG-clear above. RawConsole
    // CtrlHandler swallows any control event that still arrives (Ctrl+Break
    // or an external GenerateConsoleCtrlEvent) while raw mode is on.
    DWORD rawMode =
      g_oldConsoleMode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_QUICK_EDIT_MODE | ENABLE_PROCESSED_INPUT);
    // Deliver special keys (arrows, Home/End, Delete...) as VT escape sequences
    // instead of 0xE0/0x00-prefixed scan-code pairs
    rawMode |= ENABLE_VIRTUAL_TERMINAL_INPUT;
    if (SetConsoleMode(g_hConsole, rawMode)) {
      applied = true;
    } else {
      // Legacy consoles may not support ENABLE_VIRTUAL_TERMINAL_INPUT - retry
      // without it so raw mode still applies
      applied = SetConsoleMode(g_hConsole, rawMode & ~ENABLE_VIRTUAL_TERMINAL_INPUT) != 0;
    }
  }
  // Only set g_rawMode when the console was actually put into raw mode.
  // Without this guard the flag lies about the real state, and
  // RawConsoleCtrlHandler swallows Ctrl+C even though the console is
  // still in cooked mode - leaving the user unable to interrupt.
  if (applied) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != INVALID_HANDLE_VALUE) {
      DWORD outMode = 0;
      if (GetConsoleMode(hOut, &outMode)) {
        outMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
        SetConsoleMode(hOut, outMode);
      }
    }
    g_rawMode = true;
  }
}

void DisableRaw() {
  if (!g_rawMode) {
    return;
  }
  if (g_hConsole != INVALID_HANDLE_VALUE && g_consoleModeValid) {
    // Hand back a deterministic legacy cooked mode: ENABLE_VIRTUAL_TERMINAL_INPUT
    // is a raw-mode artifact (EnableRaw adds it), so strip it even if the
    // captured baseline somehow contained it - cooked line editing with the
    // VT-input bit set has undefined-ish interactions in legacy paths.
    SetConsoleMode(g_hConsole, g_oldConsoleMode & ~ENABLE_VIRTUAL_TERMINAL_INPUT);
  }
  g_rawMode = false;
  SetConsoleCtrlHandler(RawConsoleCtrlHandler, FALSE);
}

int ReadByte() {
  LOG_V << "ReadByte: enter (blocking _getch)";
  int c = _getch();
  return c;
}

#endif  // !_WIN32

// Crash-path terminal restore (see the declaration in terminal.h): undoes
// setRawMode(true) from the crash handlers - they _Exit past atexit, so the
// atexit hooks never run on signal-killed processes. The raw-mode state and
// the per-platform restore bodies live in the anonymous namespace above;
// both arms are async-signal-safe (tcsetattr / SetConsoleMode are syscalls,
// SIGTTOU stays blocked on POSIX).
void CrashRestoreTerminal() {
#if !defined(_WIN32)
  AtExitRestoreTerm();
#else
  AtExitRestoreConsole();
#endif
}

}  // namespace vm
}  // namespace lang
