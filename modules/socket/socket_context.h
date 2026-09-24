#ifndef __SOCKET_CONTEXT_H__
#define __SOCKET_CONTEXT_H__

#include <stddef.h>
#include <atomic>

typedef struct SocketContext {
  void *handle;
  void *langCoro;
  void *langApi;
  void *userData;
  int resultType;
  long resultInt;
  double resultFloat;
  const char *resultStr;
  void *resultObj;
  int resultPort;
  const char *peerHost;  // heap-allocated (strdup), freed by SocketContextFree
  double timeoutSec;     // configured timeout (0.0 = none) for connect/recv
  int connectError;      // one of SOCK_CONNECT_ERR_* when handle==NULL on fail
  int firstErrcode;      // first SO_ERROR observed (0 = none yet)
  int resultStatus;      // 0 = no result, 1 = success/result ready
  int op;                // 0 = none, 1 = connect, 2 = tcp recv, 3 = udp recvfrom
  void *timerHandle;     // active event-loop timer, or NULL; deleted on completion
  int cancelled;         // 1 = operation cancelled (timeout/error on resume);
                         // bg connect callback must check and free ctx itself

  // Refcount: 1 = the owner side (coro resume / close / finalize paths). Each
  // still-queued posted completion callback (the async TCP connect handoff)
  // holds one extra reference, so a close or teardown that races the pending
  // post can never free the context out from under the loop-side dispatcher -
  // the dispatcher would otherwise re-register watchers and clobber whatever
  // allocation recycled the memory. The last release destroys the context.
  std::atomic<int> refs;
} SocketContext;

SocketContext *SocketContextNew(void);
// Owner-side lifetime API. SocketContextRetain is for pending posted
// callbacks; every "done with this context" path calls Release, which
// destroys when the count reaches zero.
void SocketContextRetain(SocketContext *ctx);
void SocketContextRelease(SocketContext *ctx);
// Internal: unconditional destroy. Only SocketContextRelease may call it.
void SocketContextFree(SocketContext *ctx);

#endif
