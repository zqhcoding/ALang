#ifndef __SOCKET_CONTEXT_H__
#define __SOCKET_CONTEXT_H__

#include <stddef.h>

typedef struct SocketContext {
  void *handle;
  void *alangCoro;
  void *alangApi;
  void *userData;
  int resultType;
  long resultInt;
  double resultFloat;
  const char *resultStr;
  void *resultObj;
  int resultPort;
  const char *peerHost;
} SocketContext;

SocketContext *SocketContextNew(void);
void SocketContextFree(SocketContext *ctx);

#endif
