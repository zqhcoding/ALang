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
  int op;                // 0 = none, 1 = connect, 2 = tcp recv, 3 = udp recvfrom,
                         // 4 = tcp accept (parked on the listener ctx)
  void *timerHandle;     // active event-loop timer, or NULL; deleted on completion
  int cancelled;         // 1 = operation cancelled (timeout/error on resume);
                         // bg connect callback must check and free ctx itself
  int recvArmed;         // 1 = a recv/recvfrom wait owns this ctx's read events
                         // until it delivers one outcome; later events stay
                         // inert until the next recv re-arms the wait

  // Manual-listener state (tcpListen manual=true): the listener accepts
  // connections into a bounded pending queue instead of running the built-in
  // echo service; tcpAccept drains the queue or parks until a connection
  // arrives. Overflow connections are closed (rejected).
  int manualAccept;    // 0 = built-in echo listener, 1 = manual accept
  int pendingFds[16];  // accepted fds queued for the next tcpAccept
  int pendingCount;
  int recvMax;  // tcpRecvBytes per-call read cap (bytes)
  // Handle kind carried by the container object owning this context:
  // 0 = a tcpConnect/tcpAccept connection, 1 = a tcpListen listener,
  // 2 = a udpBind UDP handle. The typed-error contract distinguishes
  // "not this module's handle at all" (TypeError) from "a handle of the
  // wrong family" (also TypeError), so recv/send entry points can reject
  // a connection parked on a listener fd or a datagram call on a TCP
  // socket instead of failing deep inside a syscall with a confusing error.
  int kind;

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
