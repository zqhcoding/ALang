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
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>

// Blocking pump — called by VM when all coroutines are I/O-waiting
void NetAdapterBlockingPump(void *ctx) {
  void *loop = NetHvGetLoop();
  NetHvBlockingPump(loop);
}

// Resume coroutine — called by libhv callbacks when I/O completes
void NetAdapterResumeCoro(void *api, void *hf, void *io_context) {
  auto *alangApi = static_cast<alang_module_api_t *>(api);
  alangApi->CoroResume(alangApi, hf, io_context);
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
  if (argc < 1 || args[0].type != ALANG_SLOT_INT) {
    alang_slot_t result;
    result.type = ALANG_SLOT_VOID;
    return result;
  }

  uint32_t delay_ms = (uint32_t)args[0].value.int_val;

  // Create context for this sleep operation
  NetContext *ctx = NetContextNew();
  ctx->alang_coro = api->heap_frame;
  ctx->alang_api = api;
  ctx->handle = NetHvAddTimer(NetHvGetLoop(), delay_ms, OnTimerExpired, ctx, 0);

  // Yield coroutine — returns 0 on first call, 1 on resume
  int yieldResult = api->CoroPause(api, ctx);

  if (yieldResult == 1) {
    // Resumed — timer fired, free context
    NetContextFree(ctx);
    return api->MakeVoid();
  }

  // Yielded (first call) — return void, coroutine will be resumed by timer callback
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

// TCP stubs — will implement in 3.7
alang_slot_t NetTcpListen(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpConnect(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpSend(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpRecv(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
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