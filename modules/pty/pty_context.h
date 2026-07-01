#ifndef __PTY_CONTEXT_H__
#define __PTY_CONTEXT_H__

struct PtyAsyncContext {
  void *alangCoro;
  void *alangApi;
  int masterFd;
  int timeoutMs;
  char *resultStr;
  char *errorMsg;
};

#endif  // __PTY_CONTEXT_H__
