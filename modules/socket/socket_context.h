#ifndef __SOCKET_CONTEXT_H__
#define __SOCKET_CONTEXT_H__

#include <stddef.h>
#include <atomic>

// Fields touched by more than one thread class (event-loop callbacks, worker
// coroutines doing recv/send/close, the background connect thread) are
// std::atomic. Everything else is written by one owner before any handoff.
// Loads and stores use default sequencing; the wake paths (the coroutine
// table's Wake entry) still provide the ordering edge for outcome data,
// the atomics close the unsynchronized windows (close-vs-recv, timeout-vs-
// recv, wake-vs-park-setup).
typedef struct SocketContext {
  std::atomic<void *> handle{nullptr};  // fd stored as an intptr-sized value
  std::atomic<void *> langCoro{nullptr};
  std::atomic<void *> langApi{nullptr};
  void *userData{nullptr};
  int resultType{0};
  std::atomic<long> resultInt{0};
  double resultFloat{0.0};
  std::atomic<const char *> resultStr{nullptr};
  void *resultObj{nullptr};
  int resultPort{0};
  const char *peerHost{nullptr};             // heap-allocated (strdup), freed by SocketContextFree
  double timeoutSec{0.0};                    // configured timeout (0.0 = none) for connect/recv
  std::atomic<int> connectError{0};          // one of SOCK_CONNECT_ERR_* when handle==NULL on fail
  std::atomic<int> firstErrcode{0};          // first SO_ERROR observed (0 = none yet)
  std::atomic<int> resultStatus{0};          // 0 = no result, 1 = success/result ready
  std::atomic<int> op{0};                    // 0 = none, 1 = connect, 2 = tcp recv, 3 = udp recvfrom,
                                             // 4 = tcp accept (parked on the listener ctx)
  std::atomic<void *> timerHandle{nullptr};  // active event-loop timer, or NULL; deleted on completion
  std::atomic<void *> fdHandle{nullptr};     // active loop fd watch, or NULL; closed on completion
  std::atomic<int> cancelled{0};             // 1 = operation cancelled (timeout/error on resume);
                                             // bg connect callback must check and free ctx itself
  std::atomic<int> recvArmed{0};             // 1 = a recv/recvfrom wait owns this ctx's read events
                                             // until it delivers one outcome; later events stay
                                             // inert until the next recv re-arms the wait
  // 1 = the fd has been claimed for teardown. Every raw-close path claims it
  // first (exchange 0->1), so exactly one closer runs the close: two
  // check-then-act closers (close vs timeout vs finalize) used to both pass
  // the handle!=nullptr test and close the same fd twice - the second close
  // landed on a fd number the kernel had already handed to a newer socket
  // and killed that stranger mid-connect. Re-arm sites recheck this flag
  // after arming and revert the fresh watch, because a claim landing between
  // the arm and the close leaves a watch registered on an fd the closer
  // then closes (kernel auto-deregisters; the watcher table keeps the stale
  // entry and every later watch on the recycled fd number fails on it).
  std::atomic<int> closed{0};

  // Manual-listener state (tcpListen manual=true): the listener accepts
  // connections into a bounded pending queue instead of running the built-in
  // echo service; tcpAccept drains the queue or parks until a connection
  // arrives. Overflow connections are closed (rejected).
  int manualAccept{0};   // 0 = built-in echo listener, 1 = manual accept
  int pendingFds[16]{};  // accepted fds queued for the next tcpAccept
  std::atomic<int> pendingCount{0};
  std::atomic<int> recvMax{0};  // tcpRecvBytes per-call read cap (bytes)
  // Handle kind carried by the container object owning this context:
  // 0 = a tcpConnect/tcpAccept connection, 1 = a tcpListen listener,
  // 2 = a udpBind UDP handle, 3 = a unixConnect connection. The
  // typed-error contract distinguishes "not this module's handle at all"
  // (TypeError) from "a handle of the wrong family" (also TypeError), so
  // recv/send entry points can reject a connection parked on a listener fd
  // or a datagram call on a TCP socket instead of failing deep inside a
  // syscall with a confusing error.
  int kind{0};

  // Refcount: 1 = the owner side (coro resume / close / finalize paths). Each
  // still-queued posted completion callback (the async TCP connect handoff)
  // holds one extra reference, so a close or teardown that races the pending
  // post can never free the context out from under the loop-side dispatcher -
  // the dispatcher would otherwise re-register watchers and clobber whatever
  // allocation recycled the memory. The last release destroys the context.
  std::atomic<int> refs{1};
} SocketContext;

// The handle stores the fd as an intptr-sized value; the load pairs with the
// closer's null store.
inline int SocketCtxFd(const SocketContext *ctx) {
  return static_cast<int>(reinterpret_cast<intptr_t>(static_cast<void *>(ctx->handle.load())));
}

SocketContext *SocketContextNew(void);
// Owner-side lifetime API. SocketContextRetain is for pending posted
// callbacks; every "done with this context" path calls Release, which
// destroys when the count reaches zero.
void SocketContextRetain(SocketContext *ctx);
void SocketContextRelease(SocketContext *ctx);
// Internal: unconditional destroy. Only SocketContextRelease may call it.
void SocketContextFree(SocketContext *ctx);

#endif
