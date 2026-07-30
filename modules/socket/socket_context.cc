#include "socket_context.h"
#include <cstdlib>

SocketContext *SocketContextNew(void) {
  auto *ctx = (SocketContext *)calloc(1, sizeof(SocketContext));
  return ctx;
}

void SocketContextFree(SocketContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  if (ctx->resultStr != nullptr) {
    free((void *)ctx->resultStr);
  }
  if (ctx->peerHost != nullptr) {
    free((void *)ctx->peerHost);
  }
  free(ctx);
}
