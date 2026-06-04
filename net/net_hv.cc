/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include "net_hv.h"

#include <hv/hloop.h>
#include <cstdlib>

// Singleton event loop
static hloop_t *g_loop = nullptr;

void *NetHvGetLoop(void) {
  if (g_loop == nullptr) {
    g_loop = hloop_new(HLOOP_FLAG_AUTO_FREE);
  }
  return g_loop;
}

void NetHvBlockingPump(void *loop) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }
  // Run until at least one event fires — blocks until I/O callback completes
  hloop_run((hloop_t *)loop);
}

// Internal wrapper: htimer_cb that extracts userdata and calls user's void(*)(void*) callback
static void HvTimerWrapper(htimer_t *timer) {
  // Retrieve the user callback and context stored in timer's userdata
  // We store a struct with both callback and context
  struct TimerWrapperCtx {
    void (*user_cb)(void *ctx);
    void *user_ctx;
  };
  TimerWrapperCtx *wctx = (TimerWrapperCtx *)hevent_userdata(timer);
  if (wctx != nullptr) {
    wctx->user_cb(wctx->user_ctx);
    // Free wrapper context after one-shot timer fires
    if (wctx->user_ctx != nullptr) {
      // Don't free here — the adapter manages NetContext lifetime
    }
    free(wctx);
  }
}

// Timer
void *NetHvAddTimer(void *loop, uint32_t delay_ms, void (*cb)(void *ctx), void *ctx, uint32_t repeat) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }
  // Allocate wrapper context that holds both user callback and user context
  struct TimerWrapperCtx {
    void (*user_cb)(void *ctx);
    void *user_ctx;
  };
  TimerWrapperCtx *wctx = (TimerWrapperCtx *)calloc(1, sizeof(TimerWrapperCtx));
  wctx->user_cb = cb;
  wctx->user_ctx = ctx;

  htimer_t *timer = htimer_add((hloop_t *)loop, HvTimerWrapper, delay_ms, repeat);
  if (timer != nullptr) {
    hevent_set_userdata(timer, wctx);
  } else {
    free(wctx);
  }
  return timer;
}

void NetHvDelTimer(void *timer) {
  if (timer != nullptr) {
    htimer_del((htimer_t *)timer);
  }
}

// Get userdata from timer handle (for callback retrieval)
void *NetHvGetTimerUserdata(void *timer) {
  return hevent_userdata(timer);
}

// DNS — stub, will implement with hresolver_gethostbyname
int NetHvDnsResolve(void *loop, const char *hostname, void (*cb)(void *ctx, const char *ip), void *ctx) {
  // TODO: implement with hresolver_gethostbyname
  return -1;
}

// TCP — stubs
void *NetHvTcpListen(void *loop, const char *host, int port,
                      void (*on_accept)(void *ctx, void *client_io), void *ctx) {
  // TODO: implement with hio_create_tcp_server
  return nullptr;
}

void *NetHvTcpConnect(void *loop, const char *host, int port,
                       void (*on_connect)(void *ctx), void (*on_read)(void *ctx, const char *data, int len),
                       void *ctx) {
  // TODO: implement with hio_create_tcp_client
  return nullptr;
}

int NetHvTcpWrite(void *handle, const char *data, int len) {
  // TODO: implement with hio_write
  return -1;
}

void NetHvTcpReadStart(void *handle) {
  // TODO: implement with hio_read
}

void NetHvTcpClose(void *handle) {
  // TODO: implement with hio_close
}

// UDP — stubs
void *NetHvUdpBind(void *loop, const char *host, int port,
                    void (*on_read)(void *ctx, const char *data, int len, const char *peer_host, int peer_port),
                    void *ctx) {
  // TODO: implement with hio_create_udp_server
  return nullptr;
}

int NetHvUdpSendto(void *handle, const char *data, int len, const char *host, int port) {
  // TODO: implement with hio_sendto
  return -1;
}

void NetHvUdpClose(void *handle) {
  // TODO
}

// HTTP client — stubs
void *NetHvHttpGet(void *loop, const char *url,
                    void (*on_response)(void *ctx, int status, const char *body, int body_len), void *ctx) {
  // TODO: implement with http_client_t
  return nullptr;
}

void *NetHvHttpPost(void *loop, const char *url, const char *body, int body_len,
                     void (*on_response)(void *ctx, int status, const char *resp_body, int resp_len), void *ctx) {
  // TODO
  return nullptr;
}

// HTTP server — stub
void *NetHvHttpServe(void *loop, const char *host, int port) {
  // TODO: implement with http_server_t
  return nullptr;
}