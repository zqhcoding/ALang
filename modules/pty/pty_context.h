#ifndef __PTY_CONTEXT_H__
#define __PTY_CONTEXT_H__

struct PtyAsyncContext {
  void *langCoro;
  void *langApi;
  int masterFd;
  int timeoutMs;
  void *readHandle;  // Windows ConPTY: output read handle (unused on POSIX)
  char *resultStr;
  int resultStrLen;  // byte length of resultStr (readBytes path)
  char *errorMsg;
};

#endif  // __PTY_CONTEXT_H__
