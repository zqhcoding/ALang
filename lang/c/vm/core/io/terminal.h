#ifndef __VM_TERMINAL_H__
#define __VM_TERMINAL_H__

// Terminal raw-mode ownership for the VM's interactive stdin paths
// (setRawMode/readRaw/readLine) and the crash-dump forensics path.
//
// Extracted from vm.cc so the crash dumper (signal context, must stay
// dependency-light) can restore the terminal without pulling in the whole
// VM header, and so the raw-mode state has a single owner shared by the
// stdin instructions, the atexit hooks and CrashRestoreTerminal.

namespace lang {
namespace vm {

// Crash-path terminal restore: undoes setRawMode(true) from the signal/
// abort/SEH crash handlers before the forensics run. Those handlers _Exit
// past atexit, so without this a TUI app dying in raw mode leaves the
// user's terminal without echo or line discipline. Async-signal-safe on
// POSIX (tcsetattr + pthread_sigmask only); WinAPI-only on Windows.
void CrashRestoreTerminal();

// Raw-mode switch used by the interactive stdin instructions. EnableRaw
// re-applies the raw attributes on every call (termios is shared state
// other processes may rewrite, so raw mode is an enforced invariant, not
// a one-shot move); DisableRaw hands back the captured cooked baseline.
void EnableRaw();
void DisableRaw();

// Blocking single-byte read from stdin (raw-mode key stream).
int ReadByte();

// True when stdin reads must bypass the event loop and read synchronously
// (regular files and non-tty character devices - event-driven waits are
// meaningless or broken for them). Cached per process.
bool StdinReadsSync();

// Pushback byte shared between the synchronous stdin reader and ReadByte:
// the sync reader sometimes consumes one byte too many and hands it back.
// TakeStdinSyncPushback returns it (-1 = none) and clears the slot.
int TakeStdinSyncPushback();
void SetStdinSyncPushback(int c);

#ifdef _WIN32
// The console input source: the standard input handle when it is a real
// console, otherwise CONIN$ when running under a pseudo-console (ConPTY,
// e.g. Windows Terminal). Returned as void* (HANDLE); shared by the
// console-record paths in vm.cc and EnableRaw's Windows arm.
void *GetConsoleInputSource();
#endif

}  // namespace vm
}  // namespace lang
#endif  // __VM_TERMINAL_H__
