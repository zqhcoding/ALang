#ifndef __PTY_CONTEXT_H__
#define __PTY_CONTEXT_H__

#include <atomic>

struct PtyAsyncContext {
  void *langCoro;
  void *langApi;
  int masterFd;
  int timeoutMs;
  void *readHandle;        // Windows ConPTY: output read handle (unused on POSIX)
  void *da1Key;            // Windows: pty input write handle value for the DA1 handshake (unused on POSIX)
  void *winProcessHandle;  // Windows: child process handle for the wait drain window (unused on POSIX)
  char *resultStr;
  int resultStrLen;  // byte length of resultStr (readBytes path)
  char *errorMsg;
  // Async write payload (POSIX pool path). The data is copied out of the
  // caller's slot before the park - a parked frame's arg memory has no
  // lifetime guarantee across the wait.
  char *writeData;
  size_t writeLen;    // payload byte length
  size_t writeTotal;  // bytes written when the drain finished
  int writeErr;       // 0 ok, 1 write failed, 2 write returned 0, 3 pty closed mid-drain
  int writeErrno;     // errno captured when writeErr was set (diagnostics)
  int readErrno;      // errno captured when errorMsg was set on the async read paths (carried as .errno)
  // Set by the close/kill/terminate paths through the object's __writeCtx
  // (pool write drain) or __readCtx (pool poll/read) attribute BEFORE they
  // close the master fd: close() frees the fd number for fresh spawns, so
  // a pool job that races the close must stop at the next iteration
  // boundary instead of touching a recycled fd. A job already inside the
  // write()/read() syscall is unaffected - the fd number was resolved to
  // the original open file description at syscall entry, and the close's
  // hangup wakes it with EIO. The read side additionally releases the
  // master's open-file description promptly: a poll parked past close()
  // holds the last description reference and would delay the hangup a
  // stuck child's unblock depends on.
  std::atomic<int> cancelFlag;
  // wait() payload: captured at dispatch on the VM thread (the pool worker
  // never touches the VM heap); results are applied on resume.
  int waitChildPid;      // child to reap
  int waitPgid;          // child's process group (0 = none): the wait endpoint
                         // terminates what is left of a governed run's group
                         // before the final reap
  int waitGoverned;      // nonzero when the run enforces a capability policy
  int waitMasterFd;      // master fd to drain (-1 = none)
  int waitState;         // worker outcome: 0 = still alive after the drain
                         // (the resume hangs up + bounded-reaps), 1 = reaped
                         // (waitStatus valid), 2 = already gone (return -1)
  int waitStatus;        // raw waitpid status when waitState == 1
  char *drainedOutput;   // output captured during the drain window (may be null)
  int drainedOutputLen;  // byte length of drainedOutput (may carry NULs)
};

#endif  // __PTY_CONTEXT_H__
