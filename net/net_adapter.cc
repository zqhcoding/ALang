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
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>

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
    // Free the original context (passed via resume_context from CoroPause)
    NetContext *oldCtx = (NetContext *)api->resume_context;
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
static void OnTcpRecv(void *ctx_ptr, const char *data, int len) {
  NetContext *ctx = (NetContext *)ctx_ptr;
  if (ctx != nullptr) {
    // Store received data in context for the recv native func to pick up
    ctx->result_str = data;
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
    // Resume: connection established, start reading and create connection object
    void *handle = ctx->handle;
    NetHvTcpReadStart(handle);

    // Create connection object with .send/.recv/.close methods
    alang_slot_t connObj = api->MakeDict(api);

    // Store NetContext pointer as string in dict for method lookup
    char ctx_str[32];
    snprintf(ctx_str, sizeof(ctx_str), "%p", ctx);
    alang_slot_t ctxSlot = api->MakeString(ctx_str);
    api->DictPut(api, &connObj, api->MakeString("__ctx__"), ctxSlot);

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

// TCP send: write data to connection (synchronous — no yield)
alang_slot_t NetTcpSend(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 2) {
    return api->MakeVoid();
  }

  // Extract NetContext from connection object's __ctx__ attribute
  alang_slot_t ctxSlot = api->GetAttr(api, args[0].value.obj_val, "__ctx__");
  if (ctxSlot.type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  NetContext *ctx = nullptr;
  sscanf(ctxSlot.value.str_val, "%p", &ctx);

  const char *data = args[1].value.str_val;
  int len = (args[1].type == ALANG_SLOT_STRING) ? (int)strlen(data) : 0;

  NetHvTcpWrite(ctx->handle, data, len);

  return api->MakeInt(len);
}

// TCP recv: yield until data arrives, return received data as string
alang_slot_t NetTcpRecv(alang_module_api_t *api, alang_slot_t *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *recvCtx = (NetContext *)api->resume_context;
  if (recvCtx != nullptr) {
    // Resume: data received
    char *data_copy = (char *)malloc(recvCtx->result_int + 1);
    memcpy(data_copy, recvCtx->result_str, recvCtx->result_int);
    data_copy[recvCtx->result_int] = '\0';
    alang_slot_t result = api->MakeString(data_copy);
    free(data_copy);
    NetContextFree(recvCtx);
    return result;
  }

  if (argc < 1) {
    return api->MakeVoid();
  }

  // First call: yield until data arrives
  // Extract NetContext from connection object
  alang_slot_t ctxSlot = api->GetAttr(api, args[0].value.obj_val, "__ctx__");
  if (ctxSlot.type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  recvCtx = NetContextNew();
  recvCtx->alang_coro = api->heap_frame;
  recvCtx->alang_api = api;

  void *handle = nullptr;
  sscanf(ctxSlot.value.str_val, "%p", &handle);
  recvCtx->handle = handle;

  // Update the read callback context to use this recv context
  NetHvSetHandleUserdata(handle, recvCtx);

  // Start reading
  NetHvTcpReadStart(handle);

  api->CoroPause(api, recvCtx);
  return api->MakeVoid();
}

// TCP close: close connection (synchronous — no yield)
alang_slot_t NetTcpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid();
  }

  alang_slot_t ctxSlot = api->GetAttr(api, args[0].value.obj_val, "__ctx__");
  if (ctxSlot.type != ALANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  NetContext *ctx = nullptr;
  sscanf(ctxSlot.value.str_val, "%p", &ctx);

  NetHvTcpClose(ctx->handle);
  NetContextFree(ctx);

  return api->MakeVoid();
}

// TCP listen stub — not yet fully implemented for A-Lang handler integration
alang_slot_t NetTcpListen(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// UDP stubs — will implement in 3.8
alang_slot_t NetUdpBind(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetUdpSendto(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetUdpRecvfrom(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetUdpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// HTTP client stubs — will implement in 3.9
alang_slot_t NetHttpGet(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetHttpPost(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// HTTP server stub — will implement in 3.10
alang_slot_t NetHttpServe(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}