/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#ifndef __NET_HV_H__
#define __NET_HV_H__

#include "net_context.h"
#include <stdint.h>

// All direct libhv calls live here.
// net_adapter calls these functions — never libhv directly.

// Event loop management
void *NetHvGetLoop(void);   // Returns singleton hloop_t*
void NetHvBlockingPump(void *loop);  // Run loop until I/O events fire
void NetHvStopLoop(void *loop);     // Stop loop so blocking pump returns

// Timer
void *NetHvAddTimer(void *loop, uint32_t delayMs, void (*cb)(void *ctx), void *ctx, uint32_t repeat);
void NetHvDelTimer(void *timer);

// DNS — handled directly by net_adapter using background thread + timer callback

// Post a callback to the event loop from another thread (thread-safe via hloop_post_event)
void NetHvPostCallback(void *loop, void (*cb)(void *ctx), void *ctx);

// TCP connect info structure — used by net_adapter to pass callbacks to net_hv
struct TcpConnectInfo {
  void (*onConnect)(void *ctx);
  void (*onRead)(void *ctx, const char *data, int len);
};

// TCP
void *NetHvTcpListen(void *loop, const char *host, int port,
                      void (*onAccept)(void *ctx, void *clientIo),
                      void *ctx);
void *NetHvTcpConnect(void *loop, const char *host, int port,
                       void (*onConnect)(void *ctx),
                       void (*onRead)(void *ctx, const char *data, int len),
                       void *ctx);
int NetHvTcpWrite(void *handle, const char *data, int len);
void NetHvTcpReadStart(void *handle);
int NetHvTcpFd(void *handle);
void NetHvTcpClose(void *handle);
void NetHvTcpSetEcho(void *clientIo);

// UDP
void *NetHvUdpBind(void *loop, const char *host, int port,
                    void (*onRead)(void *ctx, const char *data, int len, const char *peerHost, int peerPort),
                    void *ctx);
int NetHvUdpSendto(void *handle, const char *data, int len, const char *host, int port);
void NetHvUdpClose(void *handle);

// HTTP response result — allocated by net_hv, freed by net_adapter
struct NetHvHttpResult {
  int status;
  char *body;
  int bodyLen;
};

// HTTP client — async (callback runs in our hloop via NetHvPostCallback marshal)
typedef void (*NetHvHttpCallback)(void *ctx, NetHvHttpResult *result);
void NetHvHttpGetAsync(const char *url, NetHvHttpCallback cb, void *ctx);

// HTTP header name-value pair for custom request headers
struct NetHvHttpHeader {
  const char *name;
  const char *value;
};

void NetHvHttpPostAsync(const char *url, const char *body, int bodyLen,
                         NetHvHttpHeader *headers, int numHeaders,
                         NetHvHttpCallback cb, void *ctx);

// HTTP server route — path → response body string
struct NetHvHttpRoute {
  const char *path;
  const char *body;
};

// HTTP server
void *NetHvHttpServe(void *loop, const char *host, int port,
                      NetHvHttpRoute *routes, int numRoutes);

// HTTP static file server — serve files from `dir` under URL path `/`
void *NetHvHttpServeDir(void *loop, const char *host, int port,
                         const char *dir);
void NetHvHttpClose(void *server);

#endif  // __NET_HV_H__