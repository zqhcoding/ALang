#ifndef __SOCKET_CONTEXT_H__
#define __SOCKET_CONTEXT_H__

#include <stddef.h>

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
  const char *peerHost;    // heap-allocated (strdup), freed by SocketContextFree
  double timeoutSec;       // configured timeout (0.0 = none) for connect/recv
  int connectError;        // one of SOCK_CONNECT_ERR_* when handle==NULL on fail
  int firstErrcode;        // first SO_ERROR observed (0 = none yet)
  int resultStatus;        // 0 = no result, 1 = success/result ready
  int op;                  // 0 = none, 1 = connect, 2 = tcp recv, 3 = udp recvfrom
  void *timerHandle;       // active event-loop timer, or NULL; deleted on completion
  int cancelled;           // 1 = operation cancelled (timeout/error on resume);
                            // bg connect callback must check and free ctx itself
} SocketContext;

SocketContext *SocketContextNew(void);
void SocketContextFree(SocketContext *ctx);

#endif
