#include "socket_context.h"
#include <cstdlib>
#include <new>

SocketContext *SocketContextNew(void) {
  // All members carry default initializers, so a plain new zeroes every
  // field including the atomics (refs starts at 1 = owner).
  return new SocketContext();
}

void SocketContextRetain(SocketContext *ctx) {
  if (ctx != nullptr) {
    // Relaxed is enough: the reference itself is handed off through the event
    // loop's post queue (mutex-protected), which already orders visibility.
    ctx->refs.fetch_add(1, std::memory_order_relaxed);
  }
}

void SocketContextRelease(SocketContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  // Acq_rel pairs both teardown paths: whichever release observes the final
  // count must see every field write made before the other side's release.
  if (ctx->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    SocketContextFree(ctx);
  }
}

void SocketContextFree(SocketContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  if (ctx->resultStr.load() != nullptr) {
    free((void *)ctx->resultStr.load());
  }
  if (ctx->peerHost != nullptr) {
    free((void *)ctx->peerHost);
  }
  delete ctx;
}
