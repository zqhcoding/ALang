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
  // Run the loop — it blocks until hloop_stop is called.
  // CoroResume calls hloop_stop after resuming coroutines, so the pump
  // returns after I/O events have been processed and coroutines resumed.
  hloop_run((hloop_t *)loop);
}

void NetHvStopLoop(void *loop) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }
  hloop_stop((hloop_t *)loop);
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

// TCP connect — creates hio_t client handle
void *NetHvTcpConnect(void *loop, const char *host, int port,
                       void (*on_connect)(void *ctx),
                       void (*on_read)(void *ctx, const char *data, int len),
                       void *ctx) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }

  // Create TcpConnectInfo to store callbacks in NetContext.user_data
  TcpConnectInfo *info = (TcpConnectInfo *)calloc(1, sizeof(TcpConnectInfo));
  info->on_connect = on_connect;
  info->on_read = on_read;
  ((NetContext *)ctx)->user_data = info;

  hio_t *io = hloop_create_tcp_client((hloop_t *)loop, host, port,
                                       nullptr, nullptr);
  if (io == nullptr) {
    free(info);
    return nullptr;
  }

  // Store NetContext as userdata
  hevent_set_userdata(io, ctx);

  // Set connect callback
  hio_setcb_connect(io, [](hio_t *io) {
    void *ctx = hevent_userdata(io);
    if (ctx != nullptr) {
      NetContext *netCtx = (NetContext *)ctx;
      TcpConnectInfo *info = (TcpConnectInfo *)netCtx->user_data;
      if (info != nullptr && info->on_connect != nullptr) {
        info->on_connect(ctx);
      }
    }
  });

  // Set read callback
  hio_setcb_read(io, [](hio_t *io, void *buf, int len) {
    void *ctx = hevent_userdata(io);
    if (ctx != nullptr) {
      NetContext *netCtx = (NetContext *)ctx;
      TcpConnectInfo *info = (TcpConnectInfo *)netCtx->user_data;
      if (info != nullptr && info->on_read != nullptr) {
        info->on_read(ctx, (const char *)buf, len);
      }
    }
  });

  // Set close callback
  hio_setcb_close(io, [](hio_t *io) {
    // Connection closed
  });

  return io;
}

int NetHvTcpWrite(void *handle, const char *data, int len) {
  if (handle == nullptr) {
    return -1;
  }
  return hio_write((hio_t *)handle, data, len);
}

void NetHvTcpReadStart(void *handle) {
  if (handle != nullptr) {
    hio_read((hio_t *)handle);
  }
}

void NetHvTcpClose(void *handle) {
  if (handle != nullptr) {
    hio_close((hio_t *)handle);
  }
}

void NetHvSetHandleUserdata(void *handle, void *ctx) {
  if (handle != nullptr) {
    hevent_set_userdata((hio_t *)handle, ctx);
  }
}

// TCP listen — creates TCP server
// Global accept info pointer (since libhv accept cb receives client_io, not server_io)
static void *g_listen_info = nullptr;

void *NetHvTcpListen(void *loop, const char *host, int port,
                      void (*on_accept)(void *ctx, void *client_io), void *ctx) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }

  struct ListenInfo {
    void (*on_accept)(void *ctx, void *client_io);
    void *ctx;
  };
  auto *info = (ListenInfo *)calloc(1, sizeof(ListenInfo));
  info->on_accept = on_accept;
  info->ctx = ctx;
  g_listen_info = info;  // Store globally for accept callback access

  hio_t *listenio = hloop_create_tcp_server((hloop_t *)loop, host, port,
                                              [](hio_t *client_io) {
                                                if (g_listen_info != nullptr) {
                                                  auto *linfo = (ListenInfo *)g_listen_info;
                                                  if (linfo->on_accept != nullptr) {
                                                    linfo->on_accept(linfo->ctx, client_io);
                                                  }
                                                }
                                              });
  if (listenio == nullptr) {
    free(info);
    g_listen_info = nullptr;
    return nullptr;
  }

  return listenio;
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