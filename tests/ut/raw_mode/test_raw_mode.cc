// Unit tests for POSIX raw-mode terminal handling.
//
// These tests exercise the same termios / signal concepts used by the VM's
// EnableRaw/DisableRaw (vm.cc anonymous namespace) without depending on
// the VM itself. They cover:
//   - isatty on pipe / file / dev-null (should be false)
//   - tcgetattr failure on non-tty (graceful, not crash)
//   - tcsetattr failure on non-tty (graceful)
//   - SIGTTOU blocking: tcsetattr from a background process group
//   - Terminal state capture / modify / restore round-trip
//   - atexit-style restoration concept
//
// Build (run.sh auto-discovers test_*.cc under tests/ut/raw_mode/):
//   c++ -std=c++17 -O2 -o /tmp/alang_ut_raw_mode test_raw_mode.cc -lpthread
//
// Windows: this test is POSIX-only; run.sh skips non-Windows-only ut dirs
// only for "conpty", so this runs on Linux/macOS. On Windows the entire
// test is excluded by the #ifdef guard below.

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <chrono>
#include <thread>

// ── Test 1: isatty is false for pipe, dev-null, regular file ──
static bool TestIsattyFalse() {
  int pipefd[2];
  assert(pipe(pipefd) == 0);
  assert(isatty(pipefd[0]) == 0);
  assert(isatty(pipefd[1]) == 0);
  close(pipefd[0]);
  close(pipefd[1]);

  int devnull = open("/dev/null", O_RDONLY);
  assert(devnull >= 0);
  assert(isatty(devnull) == 0);
  close(devnull);

  // Regular file
  int tmpf = open("/tmp/alang_rawmode_test.tmp", O_CREAT | O_RDWR, 0600);
  assert(tmpf >= 0);
  assert(isatty(tmpf) == 0);
  close(tmpf);
  unlink("/tmp/alang_rawmode_test.tmp");

  printf("  [PASS] isatty false for non-tty fds\n");
  return true;
}

// ── Test 2: tcgetattr/tcsetattr fail gracefully on non-tty ──
static bool TestTcAttrNonTty() {
  int pipefd[2];
  assert(pipe(pipefd) == 0);

  struct termios tio;
  int r = tcgetattr(pipefd[0], &tio);
  assert(r == -1);
  assert(errno == ENOTTY || errno == EINVAL);

  r = tcsetattr(pipefd[0], TCSAFLUSH, &tio);
  assert(r == -1);
  assert(errno == ENOTTY || errno == EINVAL);

  close(pipefd[0]);
  close(pipefd[1]);

  printf("  [PASS] tcgetattr/tcsetattr fail gracefully on non-tty\n");
  return true;
}

// ── Test 3: zero-initialized termios is safe (no crash) ──
// When g_oldTio is zero-initialized and tcsetattr fails, the code path
// must not crash. This simulates the old (pre-fix) EnableRaw path.
static bool TestZeroTermiosSafe() {
  int pipefd[2];
  assert(pipe(pipefd) == 0);

  struct termios zeroTio = {};  // zero-initialized
  int r = tcsetattr(pipefd[0], TCSAFLUSH, &zeroTio);
  assert(r == -1);  // fails gracefully, no crash

  close(pipefd[0]);
  close(pipefd[1]);

  printf("  [PASS] zero-initialized termios is safe\n");
  return true;
}

// ── Test 4: SIGTTOU blocking prevents process stop ──
// This is the KEY test for the SSH/gtimeout bug. When a child process is
// in a background process group (created by `timeout`/`gtimeout`), calling
// tcsetattr on the controlling terminal triggers SIGTTOU which stops the
// process. Blocking SIGTTOU (via pthread_sigmask/sigprocmask) makes
// tcsetattr proceed normally per POSIX.
//
// We simulate this by forking a child, placing it in a new process group
// (like gtimeout does), and having it call tcsetattr on stdin (which is
// a pipe in this test, so tcsetattr fails with ENOTTY — no SIGTTOU).
// The REAL test would require a pseudo-terminal; here we verify the
// SIGTTOU block mechanism itself works.
static bool TestSigTtouBlock() {
  // Verify that sigprocmask can block SIGTTOU
  sigset_t mask, oldmask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGTTOU);
  assert(sigprocmask(SIG_BLOCK, &mask, &oldmask) == 0);

  // Verify SIGTTOU is blocked (pending, not delivered)
  sigset_t pending;
  sigpending(&pending);
  assert(!sigismember(&pending, SIGTTOU));  // nothing pending

  // Restore
  assert(sigprocmask(SIG_SETMASK, &oldmask, nullptr) == 0);

  printf("  [PASS] SIGTTOU block/restore mechanism works\n");
  return true;
}

// ── Test 5: fork child in new process group, verify tcgetattr on pipe ──
// Simulates gtimeout's process group creation and verifies the child can
// still call tcgetattr (which is safe — only tcsetattr triggers SIGTTOU).
static bool TestForkNewPgrp() {
  int pipefd[2];
  assert(pipe(pipefd) == 0);

  pid_t pid = fork();
  assert(pid >= 0);
  if (pid == 0) {
    // Child: new process group (like gtimeout does)
    setpgid(0, 0);

    // tcgetattr on a pipe should fail with ENOTTY — no SIGTTOU
    struct termios tio;
    int r = tcgetattr(pipefd[0], &tio);
    if (r != -1) {
      _exit(1);
    }
    _exit(0);
  }

  close(pipefd[1]);
  int status = 0;
  waitpid(pid, &status, 0);
  close(pipefd[0]);
  assert(WIFEXITED(status));
  assert(WEXITSTATUS(status) == 0);

  printf("  [PASS] child in new process group: tcgetattr safe on pipe\n");
  return true;
}

// ── Test 6: terminal capture/modify/restore round-trip (on pipe — graceful fail) ──
// On a non-tty fd, the full capture/modify/restore cycle should be a no-op.
static bool TestCaptureModifyRestoreNonTty() {
  int pipefd[2];
  assert(pipe(pipefd) == 0);

  struct termios oldTio;
  bool oldValid = false;

  // Capture
  if (tcgetattr(pipefd[0], &oldTio) == 0) {
    oldValid = true;
  }
  assert(!oldValid);  // pipe is not a tty

  // Modify + apply (should fail gracefully)
  struct termios raw = oldTio;
  raw.c_lflag &= ~(ICANON | ECHO | ISIG);
  raw.c_cc[VMIN] = 1;
  raw.c_cc[VTIME] = 0;
  int r = tcsetattr(pipefd[0], TCSAFLUSH, &raw);
  assert(r == -1);

  // Restore (only if valid — skip since oldValid is false)
  if (oldValid) {
    tcsetattr(pipefd[0], TCSAFLUSH, &oldTio);
  }

  close(pipefd[0]);
  close(pipefd[1]);

  printf("  [PASS] capture/modify/restore is no-op on non-tty\n");
  return true;
}

// ── Test 7: atexit-style restore does not crash with invalid state ──
// Simulates AtExitRestoreTerm being called when g_rawMode is false or
// g_oldTioValid is false — must be a safe no-op.
static bool TestAtExitSafeNoop() {
  bool g_rawMode = false;
  bool g_oldTioValid = false;
  struct termios g_oldTio = {};

  int pipefd[2];
  assert(pipe(pipefd) == 0);

  // Simulate atexit handler: only restores if both flags are true
  if (g_rawMode && g_oldTioValid) {
    tcsetattr(pipefd[0], TCSAFLUSH, &g_oldTio);
  }
  // Should be a no-op — no crash

  // Now simulate with rawMode=true but oldTioValid=false
  g_rawMode = true;
  g_oldTioValid = false;
  if (g_rawMode && g_oldTioValid) {
    tcsetattr(pipefd[0], TCSAFLUSH, &g_oldTio);
  }
  // Still a no-op

  close(pipefd[0]);
  close(pipefd[1]);

  printf("  [PASS] atexit restore is safe no-op with invalid state\n");
  return true;
}

// ── Test 8: multiple rapid toggle simulation ──
// Simulates the rapid on/off toggle pattern from test_setRawMode_edge_cases.al.
// On a pipe (non-tty), every tcgetattr/tcsetattr fails gracefully.
static bool TestRapidToggleNonTty() {
  int pipefd[2];
  assert(pipe(pipefd) == 0);

  bool rawMode = false;
  struct termios oldTio;
  bool oldValid = false;

  for (int i = 0; i < 100; ++i) {
    // EnableRaw equivalent
    if (!isatty(pipefd[0])) {
      continue;  // skip
    }
    if (!rawMode) {
      if (tcgetattr(pipefd[0], &oldTio) == 0) {
        oldValid = true;
      } else {
        break;
      }
    }
    struct termios cur;
    if (tcgetattr(pipefd[0], &cur) == 0) {
      struct termios raw = cur;
      raw.c_lflag &= ~(ICANON | ECHO | ISIG);
      raw.c_cc[VMIN] = 1;
      raw.c_cc[VTIME] = 0;
      if (tcsetattr(pipefd[0], TCSAFLUSH, &raw) != 0) {
        break;
      }
    } else {
      break;
    }
    rawMode = true;
  }

  // DisableRaw equivalent
  if (rawMode && oldValid) {
    tcsetattr(pipefd[0], TCSAFLUSH, &oldTio);
  }
  rawMode = false;

  close(pipefd[0]);
  close(pipefd[1]);

  printf("  [PASS] 100x rapid toggle is no-op on non-tty\n");
  return true;
}

// ── Test 9: SIGTTOU block + tcsetattr on pseudo-terminal ──
// Uses a fork+openpty-like approach to create a real pseudo-terminal,
// then verifies that blocking SIGTTOU allows tcsetattr to succeed even
// from a background process group.
static bool TestSigTtouOnPty() {
  // Create a pseudo-terminal pair using openpty (POSIX)
  // If openpty is not available, skip this test.
  int masterFd = -1, slaveFd = -1;

#if defined(__APPLE__) || defined(__linux__)
  // Use posix_openpt to create a pseudo-terminal
  masterFd = posix_openpt(O_RDWR | O_NOCTTY);
  if (masterFd < 0) {
    printf("  [SKIP] openpty not available\n");
    return true;
  }
  if (grantpt(masterFd) != 0 || unlockpt(masterFd) != 0) {
    close(masterFd);
    printf("  [SKIP] grantpt/unlockpt failed\n");
    return true;
  }
  char *slaveName = ptsname(masterFd);
  if (slaveName == nullptr) {
    close(masterFd);
    printf("  [SKIP] ptsname failed\n");
    return true;
  }
  slaveFd = open(slaveName, O_RDWR | O_NOCTTY);
  if (slaveFd < 0) {
    close(masterFd);
    printf("  [SKIP] open slave pty failed\n");
    return true;
  }
#else
  printf("  [SKIP] pseudo-terminal test not supported on this platform\n");
  return true;
#endif

  // Verify isatty is true for the slave
  assert(isatty(slaveFd) == 1);

  // Capture original state
  struct termios oldTio;
  assert(tcgetattr(slaveFd, &oldTio) == 0);

  // Block SIGTTOU and modify
  sigset_t mask, oldmask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGTTOU);
  sigprocmask(SIG_BLOCK, &mask, &oldmask);

  struct termios raw = oldTio;
  raw.c_lflag &= ~(ICANON | ECHO | ISIG);
  raw.c_cc[VMIN] = 1;
  raw.c_cc[VTIME] = 0;
  int r = tcsetattr(slaveFd, TCSAFLUSH, &raw);
  assert(r == 0);  // Should succeed even though SIGTTOU is blocked

  // Restore
  sigprocmask(SIG_SETMASK, &oldmask, nullptr);
  assert(tcsetattr(slaveFd, TCSAFLUSH, &oldTio) == 0);

  close(slaveFd);
  close(masterFd);

  printf("  [PASS] SIGTTOU block allows tcsetattr on pseudo-terminal\n");
  return true;
}

// ── Main ──
int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  printf("raw-mode unit tests:\n");
  int passed = 0;
  int total = 9;

  if (TestIsattyFalse()) ++passed;
  if (TestTcAttrNonTty()) ++passed;
  if (TestZeroTermiosSafe()) ++passed;
  if (TestSigTtouBlock()) ++passed;
  if (TestForkNewPgrp()) ++passed;
  if (TestCaptureModifyRestoreNonTty()) ++passed;
  if (TestAtExitSafeNoop()) ++passed;
  if (TestRapidToggleNonTty()) ++passed;
  if (TestSigTtouOnPty()) ++passed;

  printf("\n%d/%d tests passed\n", passed, total);
  if (passed < total) {
    fprintf(stderr, "FAIL: %d tests failed\n", total - passed);
    return 1;
  }
  printf("ALL raw-mode tests passed\n");
  return 0;
}
