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
void *NetHvAddTimer(void *loop, uint32_t delay_ms, void (*cb)(void *ctx), void *ctx, uint32_t repeat);
void NetHvDelTimer(void *timer);

// DNS
int NetHvDnsResolve(void *loop, const char *hostname, void (*cb)(void *ctx, const char *ip), void *ctx);

// TCP connect info structure — used by net_adapter to pass callbacks to net_hv
struct TcpConnectInfo {
  void (*on_connect)(void *ctx);
  void (*on_read)(void *ctx, const char *data, int len);
};

// TCP
void *NetHvTcpListen(void *loop, const char *host, int port,
                      void (*on_accept)(void *ctx, void *client_io),
                      void *ctx);
void *NetHvTcpConnect(void *loop, const char *host, int port,
                       void (*on_connect)(void *ctx),
                       void (*on_read)(void *ctx, const char *data, int len),
                       void *ctx);
int NetHvTcpWrite(void *handle, const char *data, int len);
void NetHvTcpReadStart(void *handle);
void *NetHvTcpListen(void *loop, const char *host, int port,
                      void (*on_accept)(void *ctx, void *client_io), void *ctx);
void *NetHvTcpConnect(void *loop, const char *host, int port,
                       void (*on_connect)(void *ctx),
                       void (*on_read)(void *ctx, const char *data, int len),
                       void *ctx);
int NetHvTcpWrite(void *handle, const char *data, int len);
int NetHvTcpFd(void *handle);
void NetHvTcpClose(void *handle);
void NetHvSetHandleUserdata(void *handle, void *ctx);

// UDP
void *NetHvUdpBind(void *loop, const char *host, int port,
                    void (*on_read)(void *ctx, const char *data, int len, const char *peer_host, int peer_port),
                    void *ctx);
int NetHvUdpSendto(void *handle, const char *data, int len, const char *host, int port);
void NetHvUdpClose(void *handle);

// HTTP client
void *NetHvHttpGet(void *loop, const char *url,
                    void (*on_response)(void *ctx, int status, const char *body, int body_len),
                    void *ctx);
void *NetHvHttpPost(void *loop, const char *url, const char *body, int body_len,
                     void (*on_response)(void *ctx, int status, const char *resp_body, int resp_len),
                     void *ctx);

// HTTP server
void *NetHvHttpServe(void *loop, const char *host, int port);

#endif  // __NET_HV_H__