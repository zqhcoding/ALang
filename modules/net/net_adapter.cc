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

#include <hv/hlog.h>

#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <thread>
#include <vector>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>

// Encode/decode opaque pointers as strings for cross-boundary handle passing.
// Uses uintptr_t instead of %p for reliable round-trip (C standard makes %p
// format implementation-defined).
static LangSlot PtrToSlot(LangModuleApi *api, void *ptr) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%lu", (uintptr_t)ptr);
  return api->MakeString(buf);
}

static void *SlotToPtr(const LangSlot &slot) {
  if (slot.type != LANG_SLOT_STRING) return nullptr;
  uintptr_t val = 0;
  sscanf(slot.value.strVal, "%lu", &val);
  return (void *)val;
}

// Blocking pump — called by VM when all coroutines are I/O-waiting
void NetAdapterBlockingPump(void *ctx) {
  (void)ctx;
  NetHvBlockingPump(NetHvGetLoop());
}

// Resume coroutine — called by libhv callbacks when I/O completes
// After resuming, stop the event loop so the blocking pump returns
void NetAdapterResumeCoro(void *api, void *hf, void *ioContext) {
  auto *alangApi = static_cast<LangModuleApi *>(api);
  alangApi->CoroUnblock(alangApi, hf, ioContext);
  // Stop event loop so blocking pump returns to RunCoroUntilDone
  NetHvStopLoop(NetHvGetLoop());
}

// Timer callback — called by libhv wrapper when timer fires
static void OnTimerExpired(void *ctxPtr) {
  NetContext *ctx = (NetContext *)ctxPtr;
  if (ctx != nullptr) {
    auto *api = (LangModuleApi *)ctx->alangApi;
    NetAdapterResumeCoro(api, ctx->alangCoro, ctx);
  }
}

// Timer/sleep: yield coroutine for ms milliseconds, then resume
LangSlot NetSleep(LangModuleApi *api, LangSlot *args, int argc) {
  // Check for resume first — timer fired, we're being re-dispatched
  if (api->resumeContext != nullptr) {
    NetContext *oldCtx = (NetContext *)api->resumeContext;
    NetHvDelTimer(oldCtx->handle);  // Release one-shot timer handle
    NetContextFree(oldCtx);
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    LangSlot result;
    result.type = LANG_SLOT_VOID;
    return result;
  }

  uint32_t delayMs = (uint32_t)args[0].value.intVal;

  // First call: create context, add timer, yield
  NetContext *ctx = NetContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->handle = NetHvAddTimer(NetHvGetLoop(), delayMs, OnTimerExpired, ctx, 0);

  // Yield coroutine — the timer callback will resume this coroutine
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// DNS callback — posted via hloop_post_event from background thread
static void OnDnsResolved(void *ctxPtr) {
  NetContext *ctx = (NetContext *)ctxPtr;
  if (ctx == nullptr) {
    return;
  }
  auto *api = (LangModuleApi *)ctx->alangApi;
  NetAdapterResumeCoro(api, ctx->alangCoro, ctx);
}

// DNS: async resolution using getaddrinfo in background thread + hloop_post_event + CoroBlock yield
LangSlot NetDnsResolve(LangModuleApi *api, LangSlot *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume: DNS result already stored in ctx->resultStr by background thread
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      free((void *)ctx->resultStr);
      ctx->resultStr = nullptr;
      NetContextFree(ctx);
      return result;
    }
    NetContextFree(ctx);
    return api->MakeString("");
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *hostname = args[0].value.strVal;

  // Create context for this DNS request
  ctx = NetContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->resultStr = nullptr;

  // Launch background thread to do getaddrinfo (non-blocking for other coroutines)
  char *hostnameCopy = strdup(hostname);
  std::thread([ctx, hostnameCopy]() {
    struct addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *resultList = nullptr;

    int rc = getaddrinfo(hostnameCopy, nullptr, &hints, &resultList);
    if (rc != 0 || resultList == nullptr) {
      freeaddrinfo(resultList);
      ctx->resultStr = nullptr;
    } else {
      struct sockaddr_in *addr = (struct sockaddr_in *)resultList->ai_addr;
      char ipStr[INET_ADDRSTRLEN];
      inet_ntop(AF_INET, &addr->sin_addr, ipStr, INET_ADDRSTRLEN);
      ctx->resultStr = strdup(ipStr);
      freeaddrinfo(resultList);
    }
    free(hostnameCopy);

    // Thread-safe: post callback to libhv event loop to resume coroutine
    NetHvPostCallback(NetHvGetLoop(), OnDnsResolved, ctx);
  }).detach();

  // Yield coroutine — background thread will resume via timer callback
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// TCP connect callback — called by libhv when connection established
static void OnTcpConnect(void *ctxPtr) {
  NetContext *ctx = (NetContext *)ctxPtr;
  if (ctx != nullptr) {
    auto *api = (LangModuleApi *)ctx->alangApi;
    NetAdapterResumeCoro(api, ctx->alangCoro, ctx);
  }
}

// TCP recv callback — called by libhv when data arrives
// Copies data immediately (libhv buffer may be reused after callback returns)
static void OnTcpRecv(void *ctxPtr, const char *data, int len) {
  NetContext *ctx = (NetContext *)ctxPtr;
  if (ctx != nullptr) {
    // Free previous result buffer if any (from prior recv)
    if (ctx->resultStr != nullptr) {
      free((void *)ctx->resultStr);
    }
    char *dataCopy = (char *)malloc(len + 1);
    memcpy(dataCopy, data, len);
    dataCopy[len] = '\0';
    ctx->resultStr = dataCopy;
    ctx->resultInt = len;
    ctx->resultType = 3;  // string result
    auto *api = (LangModuleApi *)ctx->alangApi;
    NetAdapterResumeCoro(api, ctx->alangCoro, ctx);
  }
}

// TCP connect: create connection, yield until connected, return connection object
LangSlot NetTcpConnect(LangModuleApi *api, LangSlot *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume: connection established, create connection object

    // Create connection object
    LangSlot connObj = api->MakeDict(api);

    // Store NetContext pointer as string attr on the connection object
    // Use SetAttr (not DictPut) — GetAttr looks up obj->attrs map
    api->SetAttr(api, connObj.value.objVal, "__ctx__", PtrToSlot(api, ctx));

    return connObj;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  // First call: create connection and yield
  ctx = NetContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  // Create TCP connection with connect and read callbacks
  void *handle = NetHvTcpConnect(NetHvGetLoop(), host, port, OnTcpConnect, OnTcpRecv, ctx);
  if (handle == nullptr) {
    NetContextFree(ctx);
    return api->MakeVoid();
  }
  ctx->handle = handle;

  // Yield coroutine — wait for connection to establish
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// TCP send: write data to connection via libhv write queue (synchronous — no yield)
LangSlot NetTcpSend(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot = api->GetAttr(api, args[0].value.objVal, "__ctx__");
  NetContext *ctx = (NetContext *)SlotToPtr(ctxSlot);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  int len = (args[1].type == LANG_SLOT_STRING) ? (int)strlen(args[1].value.strVal) : 0;
  if (len == 0) {
    return api->MakeInt(0);
  }

  int sent = NetHvTcpWrite(ctx->handle, args[1].value.strVal, len);
  return api->MakeInt(sent);
}

// TCP recv: read data from connection (yield until data arrives)
LangSlot NetTcpRecv(LangModuleApi *api, LangSlot *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume: data received (already copied by OnTcpRecv callback)
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      free((void *)ctx->resultStr);  // Free owned buffer — InternString owns its own copy
      ctx->resultStr = nullptr;
      return result;
    }
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  // First call: yield until data arrives
  LangSlot ctxSlot = api->GetAttr(api, args[0].value.objVal, "__ctx__");
  if (ctxSlot.type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  ctx = (NetContext *)SlotToPtr(ctxSlot);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->resultStr = nullptr;
  ctx->resultInt = 0;

  NetHvTcpReadStart(ctx->handle);

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// TCP close: close connection (synchronous — no yield)
LangSlot NetTcpClose(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot = api->GetAttr(api, args[0].value.objVal, "__ctx__");
  NetContext *ctx = (NetContext *)SlotToPtr(ctxSlot);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  NetHvTcpClose(ctx->handle);
  NetContextFree(ctx);  // NetContextFree frees resultStr, peerHost, userData

  return api->MakeVoid();
}

// Accept callback for TCP echo server
static void OnAccept(void *ctx, void *clientIo) {
  (void)ctx;
  NetHvTcpSetEcho(clientIo);
}

// TCP listen: start a TCP echo server on host:port (synchronous — no yield)
// Returns server handle as string, or void on failure
LangSlot NetTcpListen(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  void *server = NetHvTcpListen(NetHvGetLoop(), host, port, OnAccept, nullptr);
  if (server == nullptr) {
    return api->MakeVoid();
  }

  return PtrToSlot(api, server);
}

// UDP read callback — called by libhv when UDP data arrives
static void OnUdpRead(void *ctxPtr, const char *data, int len, const char *peerHost, int peerPort) {
  NetContext *ctx = (NetContext *)ctxPtr;
  if (ctx == nullptr) return;

  char *dataCopy = (char *)malloc(len + 1);
  if (dataCopy == nullptr) return;
  memcpy(dataCopy, data, len);
  dataCopy[len] = '\0';

  // Free previous result if any
  if (ctx->resultStr != nullptr) {
    free((void *)ctx->resultStr);
  }
  if (ctx->peerHost != nullptr) {
    free((void *)ctx->peerHost);
  }

  ctx->resultStr = dataCopy;
  ctx->resultInt = len;
  ctx->resultPort = peerPort;
  ctx->peerHost = strdup(peerHost);

  auto *api = (LangModuleApi *)ctx->alangApi;
  NetAdapterResumeCoro(api, ctx->alangCoro, ctx);
}

// UDP bind: create UDP socket on host:port and start listening
// Returns handle string, or void on failure
LangSlot NetUdpBind(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  // Create NetContext to track this UDP socket
  NetContext *ctx = NetContextNew();
  ctx->alangCoro = nullptr;
  ctx->alangApi = api;
  ctx->resultStr = nullptr;
  ctx->peerHost = nullptr;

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
LangSlot NetHttpClose(LangModuleApi *api, LangSlot *args, int argc) {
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
LangSlot NetUdpSendto(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 4 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING ||
      args[2].type != LANG_SLOT_STRING || args[3].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  // Extract NetContext from handle string
  NetContext *ctx = (NetContext *)SlotToPtr(args[0]);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeInt(-1);
  }

  const char *data = args[1].value.strVal;
  int len = (int)strlen(data);
  const char *host = args[2].value.strVal;
  int port = (int)args[3].value.intVal;

  int sent = NetHvUdpSendto(ctx->handle, data, len, host, port);
  return api->MakeInt(sent);
}

// UDP recvfrom: receive datagram (yield until data arrives)
// args[0] = handle string
// Returns data string, or void on error
LangSlot NetUdpRecvfrom(LangModuleApi *api, LangSlot *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume: data already received by OnUdpRead callback
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      return result;
    }
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  // First call: extract context from handle string
  ctx = (NetContext *)SlotToPtr(args[0]);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  // Yield coroutine — wait for data to arrive
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// UDP close: close UDP socket and cleanup
LangSlot NetUdpClose(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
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

  NetContextFree(ctx);  // NetContextFree frees resultStr, peerHost, userData
  return api->MakeVoid();
}

// HTTP response callback — called on our hloop via NetHvPostCallback marshal
static void OnHttpResponse(void *ctxPtr, NetHvHttpResult *result) {
  NetContext *ctx = (NetContext *)ctxPtr;
  if (ctx == nullptr) return;

  if (result != nullptr && result->body != nullptr) {
    // Store result body string in NetContext (ownership transferred)
    ctx->resultStr = result->body;  // result->body will be freed by NetContextFree
    result->body = nullptr;         // Prevent double-free in HttpMarshalCallback
    ctx->resultInt = result->bodyLen;
    ctx->resultType = 3;  // string result

    hlogi("[HTTP] <<< status=%d bodyLen=%d", result->status, result->bodyLen);
    if (result->bodyLen == 0) {
      hlogw("[HTTP] Empty body! status=%d — may indicate stale keep-alive or server issue", result->status);
    }
  } else {
    ctx->resultStr = nullptr;
    ctx->resultType = 0;  // void result (error)

    if (result != nullptr) {
      hloge("[HTTP] <<< status=%d (body is null)", result->status);
    } else {
      hloge("[HTTP] <<< result is null (request failed or timed out)");
    }
  }

  auto *api = (LangModuleApi *)ctx->alangApi;
  NetAdapterResumeCoro(api, ctx->alangCoro, ctx);
}

// HTTP GET: async HTTP GET request (CoroBlock pattern)
// args[0] = url string
// Returns response body as string, or void on error
LangSlot NetHttpGet(LangModuleApi *api, LangSlot *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume: HTTP response available in ctx->resultStr
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      NetContextFree(ctx);
      return result;
    }
    NetContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *url = args[0].value.strVal;

  // First call: create context, fire async HTTP request, yield
  ctx = NetContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  NetHvHttpGetAsync(url, OnHttpResponse, ctx);

  // Yield coroutine — the HTTP callback will resume this coroutine
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// HTTP POST: async HTTP POST request (CoroBlock pattern)
// args[0] = url string, args[1] = body string, args[2] = headers dict (optional)
// Returns response body as string, or void on error
LangSlot NetHttpPost(LangModuleApi *api, LangSlot *args, int argc) {
  // Check if this is a resume from I/O wait
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume: HTTP response available in ctx->resultStr
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      NetContextFree(ctx);
      return result;
    }
    NetContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *url = args[0].value.strVal;
  const char *postBody = args[1].value.strVal;
  int postLen = (int)strlen(postBody);

  // Extract optional headers dict (args[2])
  std::vector<NetHvHttpHeader> headers;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[2],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *headers = static_cast<std::vector<NetHvHttpHeader> *>(userCtx);
          headers->push_back({key->value.strVal, val->value.strVal});
        }
        return 0;
      },
      &headers);
  }

  // First call: create context, fire async HTTP request, yield
  ctx = NetContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  NetHvHttpPostAsync(url, postBody, postLen, headers.data(), (int)headers.size(), OnHttpResponse, ctx);

  // Yield coroutine — the HTTP callback will resume this coroutine
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// HTTP server: start HTTP server on host:port
// args[0] = host string, args[1] = port int, args[2] = routes dict (optional)
// Routes dict: keys are URL paths, values are response body strings
// If no routes dict, serves default "/" → "Hello from A-Lang HTTP Server\n"
LangSlot NetHttpServe(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  // Extract routes from dict (optional args[2]) using DictIter API
  // Also supports string args[2] for directory-based static file serving
  if (argc >= 3 && args[2].type == LANG_SLOT_STRING) {
    // Dir mode: serve static files from directory
    void *server = NetHvHttpServeDir(nullptr, host, port, args[2].value.strVal);
    if (server == nullptr) {
      return api->MakeVoid();
    }
    return PtrToSlot(api, server);
  }

  std::vector<NetHvHttpRoute> routes;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[2],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *routes = static_cast<std::vector<NetHvHttpRoute> *>(userCtx);
          routes->push_back({key->value.strVal, val->value.strVal});
        }
        return 0;
      },
      &routes);
  }

  void *server = NetHvHttpServe(nullptr, host, port, routes.data(), (int)routes.size());
  if (server == nullptr) {
    return api->MakeVoid();
  }

  return PtrToSlot(api, server);
}

// HTTP listen and serve: start a file server and block the current coroutine.
// This is the A-Lang equivalent of Go's http.ListenAndServe.
// args[0] = host string, args[1] = port int, args[2] = dir string
LangSlot NetHttpListenAndServe(LangModuleApi *api, LangSlot *args, int argc) {
  NetContext *ctx = (NetContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume from signal handler (e.g., SIGINT) — close server and exit
    if (ctx->handle != nullptr) {
      NetHvHttpClose(ctx->handle);
      ctx->handle = nullptr;
    }
    NetContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 2) {
    api->ThrowError(api, "httpListenAndServe: expected at least 2 arguments (host, port)");
  }
  if (args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "httpListenAndServe: argument 'host' must be a string");
  }
  if (args[1].type != LANG_SLOT_INT) {
    api->ThrowError(api, "httpListenAndServe: argument 'port' must be an integer");
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;
  const char *dir = (argc >= 3 && args[2].type == LANG_SLOT_STRING) ? args[2].value.strVal : ".";

  // Start the file server in background thread
  void *server = NetHvHttpServeDir(nullptr, host, port, dir);
  if (server == nullptr) {
    return api->MakeVoid();
  }

  // Create context with server handle for cleanup on resume
  ctx = NetContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->handle = server;

  // Block current coroutine — the scheduler pump keeps the event loop running.
  // HTTP requests are handled by the server's background thread.
  // Ctrl+C terminates the process (SIGINT handling can be added later).
  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}