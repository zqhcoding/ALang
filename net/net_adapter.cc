/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include "net_adapter.h"
#include "net_hv.h"

#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>

// Encode/decode opaque pointers as strings for cross-boundary handle passing.
// Uses uintptr_t instead of %p for reliable round-trip (C standard makes %p
// format implementation-defined).
static alang_slot_t PtrToSlot(alang_module_api_t *api, void *ptr) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%lu", (uintptr_t)ptr);
  return api->MakeString(buf);
}

static void *SlotToPtr(const alang_slot_t &slot) {
  if (slot.type != ALANG_SLOT_STRING) return nullptr;
  uintptr_t val = 0;
  sscanf(slot.value.str_val, "%lu", &val);
  return (void *)val;
}

// Blocking pump — called by VM when all coroutines are I/O-waiting
void NetAdapterBlockingPump(void *ctx) {
  (void)ctx;
  NetHvBlockingPump(NetHvGetLoop());
}

// Resume coroutine — called by libhv callbacks when I/O completes
// After resuming, stop the event loop so the blocking pump returns
void NetAdapterResumeCoro(void *api, void *hf, void *io_context) {
  auto *alangApi = static_cast<alang_module_api_t *>(api);
  alangApi->CoroResume(alangApi, hf, io_context);
  // Stop event loop so blocking pump returns to RunCoroUntilDone
  NetHvStopLoop(NetHvGetLoop());
}

// Timer callback — called by libhv wrapper when timer fires
static void OnTimerExpired(void *ctx_ptr) {
  NetContext *ctx = (NetContext *)ctx_ptr;
  if (ctx != nullptr) {
    auto *api = (alang_module_api_t *)ctx->alang_api;
    NetAdapterResumeCoro(api, ctx->alang_coro, ctx);
  }
}

// Timer/sleep: yield coroutine for ms milliseconds, then resume
alang_slot_t NetSleep(alang_module_api_t *api, alang_slot_t *args, int argc) {
  // Check for resume first — timer fired, we're being re-dispatched
  if (api->resume_context != nullptr) {
    NetContext *oldCtx = (NetContext *)api->resume_context;
    NetHvDelTimer(oldCtx->handle);  // Release one-shot timer handle
    NetContextFree(oldCtx);
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != ALANG_SLOT_INT) {
    alang_slot_t result;
    result.type = ALANG_SLOT_VOID;
    return result;
  }

  uint32_t delay_ms = (uint32_t)args[0].value.int_val;

  // First call: create context, add timer, yield
  NetContext *ctx = NetContextNew();
  ctx->alang_coro = api->heap_frame;
  ctx->alang_api = api;
  ctx->handle = NetHvAddTimer(NetHvGetLoop(), delay_ms, OnTimerExpired, ctx, 0);

  // Yield coroutine — the timer callback will resume this coroutine
  api->CoroPause(api, ctx);
  return api->MakeVoid();
}

// DNS: synchronous resolution using getaddrinfo (fast, millisecond-level blocking)
alang_slot_t NetDnsResolve(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 1 || args[0].type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *hostname = args[0].value.str_val;
  struct addrinfo hints = {};
  hints.ai_family = AF_INET;  // IPv4
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *result_list = nullptr;

  int rc = getaddrinfo(hostname, nullptr, &hints, &result_list);
  if (rc != 0 || result_list == nullptr) {
    freeaddrinfo(result_list);
    return api->MakeString("");
  }

  // Extract first IPv4 address
  struct sockaddr_in *addr = (struct sockaddr_in *)result_list->ai_addr;
  char ip_str[INET_ADDRSTRLEN];
  inet_ntop(AF_INET, &addr->sin_addr, ip_str, INET_ADDRSTRLEN);
  freeaddrinfo(result_list);

  return api->MakeString(ip_str);
}

// TCP connect callback — called by libhv when connection established
static void OnTcpConnect(void *ctx_ptr) {
  NetContext *ctx = (NetContext *)ctx_ptr;
  if (ctx != nullptr) {
    auto *api = (alang_module_api_t *)ctx->alang_api;
    NetAdapterResumeCoro(api, ctx->alang_coro, ctx);
  }
}

// TCP recv callback — called by libhv when data arrives
// Copies data immediately (libhv buffer may be reused after callback returns)
static void OnTcpRecv(void *ctx_ptr, const char *data, int len) {
  NetContext *ctx = (NetContext *)ctx_ptr;
  if (ctx != nullptr) {
    // Free previous result buffer if any (from prior recv)
    if (ctx->result_str != nullptr) {
      free((void *)ctx->result_str);
    }
    char *data_copy = (char *)malloc(len + 1);
    memcpy(data_copy, data, len);
    data_copy[len] = '\0';
    ctx->result_str = data_copy;
    ctx->result_int = len;
    ctx->result_type = 3;  // string result
    auto *api = (alang_module_api_t *)ctx->alang_api;
    NetAdapterResumeCoro(api, ctx->alang_coro, ctx);
  }
}

// TCP connect: create connection, yield until connected, return connection object
alang_slot_t NetTcpConnect(alang_module_api_t *api, alang_slot_t *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resume_context;
  if (ctx != nullptr) {
    // Resume: connection established, create connection object
    void *handle = ctx->handle;

    // Create connection object
    alang_slot_t connObj = api->MakeDict(api);

    // Store NetContext pointer as string attr on the connection object
    // Use SetAttr (not DictPut) — GetAttr looks up obj->attrs map
    api->SetAttr(api, connObj.value.obj_val, "__ctx__", PtrToSlot(api, ctx));

    return connObj;
  }

  if (argc < 2 || args[0].type != ALANG_SLOT_STRING || args[1].type != ALANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.str_val;
  int port = (int)args[1].value.int_val;

  // First call: create connection and yield
  ctx = NetContextNew();
  ctx->alang_coro = api->heap_frame;
  ctx->alang_api = api;

  // Create TCP connection with connect and read callbacks
  void *handle = NetHvTcpConnect(NetHvGetLoop(), host, port, OnTcpConnect, OnTcpRecv, ctx);
  if (handle == nullptr) {
    NetContextFree(ctx);
    return api->MakeVoid();
  }
  ctx->handle = handle;

  // Yield coroutine — wait for connection to establish
  api->CoroPause(api, ctx);
  return api->MakeVoid();
}

// TCP send: write data to connection via libhv write queue (synchronous — no yield)
alang_slot_t NetTcpSend(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 2) {
    return api->MakeVoid();
  }

  alang_slot_t ctxSlot = api->GetAttr(api, args[0].value.obj_val, "__ctx__");
  NetContext *ctx = (NetContext *)SlotToPtr(ctxSlot);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  const char *data = args[1].value.str_val;
  int len = (args[1].type == ALANG_SLOT_STRING) ? (int)strlen(data) : 0;
  if (len == 0) {
    return api->MakeInt(0);
  }

  int sent = NetHvTcpWrite(ctx->handle, data, len);
  return api->MakeInt(sent);
}

// TCP recv: read data from connection (yield until data arrives)
alang_slot_t NetTcpRecv(alang_module_api_t *api, alang_slot_t *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resume_context;
  if (ctx != nullptr) {
    // Resume: data received (already copied by OnTcpRecv callback)
    if (ctx->result_str != nullptr) {
      alang_slot_t result = api->MakeString(ctx->result_str);
      free((void *)ctx->result_str);  // Free owned buffer — InternString owns its own copy
      ctx->result_str = nullptr;
      return result;
    }
    return api->MakeVoid();
  }

  if (argc < 1) {
    return api->MakeVoid();
  }

  // First call: yield until data arrives
  alang_slot_t ctxSlot = api->GetAttr(api, args[0].value.obj_val, "__ctx__");
  if (ctxSlot.type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  ctx = (NetContext *)SlotToPtr(ctxSlot);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  ctx->alang_coro = api->heap_frame;
  ctx->alang_api = api;
  ctx->result_str = nullptr;
  ctx->result_int = 0;

  NetHvTcpReadStart(ctx->handle);

  api->CoroPause(api, ctx);
  return api->MakeVoid();
}

// TCP close: close connection (synchronous — no yield)
alang_slot_t NetTcpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid();
  }

  alang_slot_t ctxSlot = api->GetAttr(api, args[0].value.obj_val, "__ctx__");
  NetContext *ctx = (NetContext *)SlotToPtr(ctxSlot);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  NetHvTcpClose(ctx->handle);
  NetContextFree(ctx);  // NetContextFree frees result_str, peer_host, user_data

  return api->MakeVoid();
}

// Accept callback for TCP echo server
static void OnAccept(void *ctx, void *client_io) {
  (void)ctx;
  NetHvTcpSetEcho(client_io);
}

// TCP listen: start a TCP echo server on host:port (synchronous — no yield)
// Returns server handle as string, or void on failure
alang_slot_t NetTcpListen(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 2 || args[0].type != ALANG_SLOT_STRING || args[1].type != ALANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.str_val;
  int port = (int)args[1].value.int_val;

  void *server = NetHvTcpListen(NetHvGetLoop(), host, port, OnAccept, nullptr);
  if (server == nullptr) {
    return api->MakeVoid();
  }

  return PtrToSlot(api, server);
}

// UDP read callback — called by libhv when UDP data arrives
static void OnUdpRead(void *ctx_ptr, const char *data, int len, const char *peer_host, int peer_port) {
  NetContext *ctx = (NetContext *)ctx_ptr;
  if (ctx == nullptr) return;

  char *data_copy = (char *)malloc(len + 1);
  if (data_copy == nullptr) return;
  memcpy(data_copy, data, len);
  data_copy[len] = '\0';

  // Free previous result if any
  if (ctx->result_str != nullptr) {
    free((void *)ctx->result_str);
  }
  if (ctx->peer_host != nullptr) {
    free((void *)ctx->peer_host);
  }

  ctx->result_str = data_copy;
  ctx->result_int = len;
  ctx->result_port = peer_port;
  ctx->peer_host = strdup(peer_host);

  auto *api = (alang_module_api_t *)ctx->alang_api;
  NetAdapterResumeCoro(api, ctx->alang_coro, ctx);
}

// UDP bind: create UDP socket on host:port and start listening
// Returns handle string, or void on failure
alang_slot_t NetUdpBind(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 2 || args[0].type != ALANG_SLOT_STRING || args[1].type != ALANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.str_val;
  int port = (int)args[1].value.int_val;

  // Create NetContext to track this UDP socket
  NetContext *ctx = NetContextNew();
  ctx->alang_coro = nullptr;
  ctx->alang_api = api;
  ctx->result_str = nullptr;
  ctx->peer_host = nullptr;

  // Bind UDP socket with read callback
  void *handle = NetHvUdpBind(NetHvGetLoop(), host, port, OnUdpRead, ctx);
  if (handle == nullptr) {
    NetContextFree(ctx);
    return api->MakeVoid();
  }

  ctx->handle = handle;

  return PtrToSlot(api, ctx);
}

// HTTP close: stop HTTP server and free resources
alang_slot_t NetHttpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid();
  }

  void *server = SlotToPtr(args[0]);
  if (server == nullptr) {
    return api->MakeVoid();
  }

  NetHvHttpClose(server);
  return api->MakeVoid();
}

// UDP sendto: send datagram to specified host:port
// args[0] = handle string, args[1] = data string, args[2] = host string, args[3] = port int
alang_slot_t NetUdpSendto(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 4 ||
      args[0].type != ALANG_SLOT_STRING ||
      args[1].type != ALANG_SLOT_STRING ||
      args[2].type != ALANG_SLOT_STRING ||
      args[3].type != ALANG_SLOT_INT) {
    return api->MakeVoid();
  }

  // Extract NetContext from handle string
  NetContext *ctx = (NetContext *)SlotToPtr(args[0]);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeInt(-1);
  }

  const char *data = args[1].value.str_val;
  int len = (int)strlen(data);
  const char *host = args[2].value.str_val;
  int port = (int)args[3].value.int_val;

  int sent = NetHvUdpSendto(ctx->handle, data, len, host, port);
  return api->MakeInt(sent);
}

// UDP recvfrom: receive datagram (yield until data arrives)
// args[0] = handle string
// Returns data string, or void on error
alang_slot_t NetUdpRecvfrom(alang_module_api_t *api, alang_slot_t *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resume_context;
  if (ctx != nullptr) {
    // Resume: data already received by OnUdpRead callback
    if (ctx->result_str != nullptr) {
      alang_slot_t result = api->MakeString(ctx->result_str);
      return result;
    }
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  // First call: extract context from handle string
  ctx = (NetContext *)SlotToPtr(args[0]);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  ctx->alang_coro = api->heap_frame;
  ctx->alang_api = api;

  // Yield coroutine — wait for data to arrive
  api->CoroPause(api, ctx);
  return api->MakeVoid();
}

// UDP close: close UDP socket and cleanup
alang_slot_t NetUdpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 1 || args[0].type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  NetContext *ctx = (NetContext *)SlotToPtr(args[0]);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  // Close the UDP handle
  if (ctx->handle != nullptr) {
    NetHvUdpClose(ctx->handle);
    ctx->handle = nullptr;
  }

  NetContextFree(ctx);  // NetContextFree frees result_str, peer_host, user_data
  return api->MakeVoid();
}

// HTTP GET: synchronous HTTP GET request
// args[0] = url string
// Returns response body as string, or void on error
alang_slot_t NetHttpGet(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 1 || args[0].type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *url = args[0].value.str_val;

  int status = 0;
  char *body = nullptr;
  int body_len = 0;

  int ret = NetHvHttpGet(url, &status, &body, &body_len);
  if (ret != 0 || body == nullptr) {
    free(body);
    return api->MakeVoid();
  }

  alang_slot_t result = api->MakeString(body);
  free(body);
  return result;
}

// HTTP POST: synchronous HTTP POST request
// args[0] = url string, args[1] = body string, args[2] = content_type string (optional)
// Returns response body as string, or void on error
alang_slot_t NetHttpPost(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 2 ||
      args[0].type != ALANG_SLOT_STRING ||
      args[1].type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *url = args[0].value.str_val;
  const char *post_body = args[1].value.str_val;
  int post_len = (int)strlen(post_body);
  const char *content_type = (argc >= 3 && args[2].type == ALANG_SLOT_STRING) ? args[2].value.str_val : nullptr;

  int status = 0;
  char *resp_body = nullptr;
  int resp_len = 0;

  int ret = NetHvHttpPost(url, post_body, post_len, content_type, &status, &resp_body, &resp_len);
  if (ret != 0 || resp_body == nullptr) {
    free(resp_body);
    return api->MakeVoid();
  }

  alang_slot_t result = api->MakeString(resp_body);
  free(resp_body);
  return result;
}

// HTTP server: start HTTP server on host:port
// args[0] = host string, args[1] = port int, args[2] = routes dict (optional)
// Routes dict: keys are URL paths, values are response body strings
// If no routes dict, serves default "/" → "Hello from A-Lang HTTP Server\n"
alang_slot_t NetHttpServe(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 2 || args[0].type != ALANG_SLOT_STRING || args[1].type != ALANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.str_val;
  int port = (int)args[1].value.int_val;

  // Extract routes from dict (optional args[2]) using DictIter API
  std::vector<NetHvHttpRoute> routes;
  if (argc >= 3 && args[2].type == ALANG_SLOT_OBJECT) {
    api->DictIter(api, &args[2],
      [](alang_module_api_t *api, alang_slot_t *key, alang_slot_t *val, void *user_ctx) -> int {
        (void)api;
        if (key->type == ALANG_SLOT_STRING && val->type == ALANG_SLOT_STRING) {
          auto *routes = static_cast<std::vector<NetHvHttpRoute> *>(user_ctx);
          routes->push_back({key->value.str_val, val->value.str_val});
        }
        return 0;
      }, &routes);
  }

  void *server = NetHvHttpServe(nullptr, host, port, routes.data(), (int)routes.size());
  if (server == nullptr) {
    return api->MakeVoid();
  }

  return PtrToSlot(api, server);
}