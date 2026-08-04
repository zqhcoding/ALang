#ifndef __PTY_CONTEXT_H__
#define __PTY_CONTEXT_H__

struct PtyAsyncContext {
  void *alangCoro;
  void *alangApi;
  int masterFd;
  int timeoutMs;
  void *readHandle;  // Windows ConPTY: output read handle (unused on POSIX)
  char *resultStr;
  char *errorMsg;
};

#endif  // __PTY_CONTEXT_H__
