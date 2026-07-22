#include "socket_adapter.h"
#include "socket_raw.h"

#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cerrno>
#include <fcntl.h>
#include <arpa/inet.h>
#include <unistd.h>

static const char kCtxKey[] = "__ctx__";

// Forward declarations of static callbacks
static void OnTcpConnectEvent(void *ctx, int fd, uint32_t events);
static void OnTcpReadEvent(void *ctx, int fd, uint32_t events);
static void OnTcpConnectReady(void *ctx, int fd);
static void OnTcpAcceptEvent(void *ctx, int fd, uint32_t events);
static void OnUdpReadEvent(void *ctx, int fd, uint32_t events);
static void OnDnsResolved(void *ctx, const char *result);

static LangSlot SocketTcpFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, kCtxKey);
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  SocketContext *ctx = static_cast<SocketContext *>(ctxSlot.value.ptrVal);
  if (ctx != nullptr) {
    if (ctx->handle != nullptr) {
      int fd = static_cast<int>(reinterpret_cast<intptr_t>(ctx->handle));
      api->UnwatchFd(api->GetEventLoop(), fd);
      close(fd);
      ctx->handle = nullptr;
    }
    SocketContextFree(ctx);
    api->SetAttr(api, api->namespaceObj, kCtxKey, api->MakeVoid());
  }
  return api->MakeVoid();
}

// ========== TCP Connect ==========

LangSlot SocketTcpConnect(LangModuleApi *api, LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->resumeContext);
  if (ctx != nullptr) {
    if (ctx->handle == nullptr) {
      SocketContextFree(ctx);
      return api->MakeVoid();
    }
    // Resume: connect completed, return connection dict
    LangSlot connObj = api->MakeDict(api);
    api->SetAttr(api, connObj.value.objVal, kCtxKey, api->MakePtr(ctx));
    api->RegisterObjectMethod(api, connObj.value.objVal, "__finalize", SocketTcpFinalize, 0);
    return connObj;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  ctx = SocketContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  // Launch async DNS + connect in background thread
  SocketTcpConnectAsync(host, port, api, OnTcpConnectReady, ctx);

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

static void OnTcpConnectEvent(void *ctxVoid, int fd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) return;

  auto *api = static_cast<LangModuleApi *>(ctx->alangApi);

  // Check if connect succeeded
  int err = 0;
  socklen_t errlen = sizeof(err);
  getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
  if (err != 0) {
    api->UnwatchFd(api->GetEventLoop(), fd);
    close(fd);
    ctx->handle = nullptr;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
    return;
  }

  // Connected successfully — register for read events
  api->WatchFd(api->GetEventLoop(), fd, LANG_EVENT_READ,
               OnTcpReadEvent, ctx);

  // Unblock the coroutine and stop event loop so scheduler can resume it
  api->CoroUnblock(api, ctx->alangCoro, ctx);
  api->StopEventLoop(api->GetEventLoop());
}

static void OnTcpReadEvent(void *ctxVoid, int fd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) return;

  auto *api = static_cast<LangModuleApi *>(ctx->alangApi);

  char buf[4096];
  int n = (int)read(fd, buf, sizeof(buf));
  if (n > 0) {
    char *data = (char *)malloc((size_t)n + 1);
    if (data == nullptr) {
      if (ctx->resultStr != nullptr) {
        free((void *)ctx->resultStr);
        ctx->resultStr = nullptr;
      }
      ctx->handle = nullptr;
      api->CoroUnblock(api, ctx->alangCoro, ctx);
      api->StopEventLoop(api->GetEventLoop());
      return;
    }
    memcpy(data, buf, (size_t)n);
    data[n] = '\0';

    if (ctx->resultStr != nullptr) {
      free((void *)ctx->resultStr);
    }
    ctx->resultStr = data;
    ctx->resultInt = n;
    ctx->resultType = 3;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
  } else if (n == 0) {
    // Connection closed by peer — return empty string to signal EOF
    if (ctx->resultStr != nullptr) {
      free((void *)ctx->resultStr);
    }
    ctx->resultStr = strdup("");
    ctx->resultInt = 0;
    api->UnwatchFd(api->GetEventLoop(), fd);
    close(fd);
    ctx->handle = nullptr;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
  } else {
    // read() error
    if (errno == EAGAIN || errno == EINTR) {
      return;  // Keep watching
    }
    api->UnwatchFd(api->GetEventLoop(), fd);
    close(fd);
    ctx->handle = nullptr;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
  }
}

// Called on event loop thread after async DNS + connect completes
static void OnTcpConnectReady(void *ctxVoid, int fd) {
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  auto *api = static_cast<LangModuleApi *>(ctx->alangApi);

  if (fd < 0) {
    ctx->handle = nullptr;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
    return;
  }

  ctx->handle = reinterpret_cast<void *>(static_cast<intptr_t>(fd));

  int ret = api->WatchFd(api->GetEventLoop(), fd, LANG_EVENT_WRITE,
                          OnTcpConnectEvent, ctx);
  if (ret != 0) {
    close(fd);
    ctx->handle = nullptr;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
    return;
  }
  // Don't unblock — wait for EPOLLOUT (connect completion) via OnTcpConnectEvent
}

// ========== TCP Send ==========

LangSlot SocketTcpSend(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot = api->GetAttr(api, args[0].value.objVal, kCtxKey);
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  SocketContext *ctx = static_cast<SocketContext *>(ctxSlot.value.ptrVal);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  int len = (args[1].type == LANG_SLOT_STRING) ? (int)strlen(args[1].value.strVal) : 0;
  if (len == 0) {
    return api->MakeInt(0);
  }

  int fd = static_cast<int>(reinterpret_cast<intptr_t>(ctx->handle));
  int sent = SocketTcpWrite(fd, args[1].value.strVal, len);
  if (sent < 0) sent = 0;
  return api->MakeInt(sent);
}

// ========== TCP Recv ==========

LangSlot SocketTcpRecv(LangModuleApi *api, LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->resumeContext);
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      free((void *)ctx->resultStr);
      ctx->resultStr = nullptr;
      return result;
    }
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot = api->GetAttr(api, args[0].value.objVal, kCtxKey);
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }

  ctx = static_cast<SocketContext *>(ctxSlot.value.ptrVal);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->resultStr = nullptr;
  ctx->resultInt = 0;

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

// ========== TCP Close ==========

LangSlot SocketTcpClose(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    return api->MakeVoid();
  }

  LangSlot ctxSlot = api->GetAttr(api, args[0].value.objVal, kCtxKey);
  if (ctxSlot.type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  SocketContext *ctx = static_cast<SocketContext *>(ctxSlot.value.ptrVal);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  if (ctx->handle != nullptr) {
    int fd = static_cast<int>(reinterpret_cast<intptr_t>(ctx->handle));
    api->UnwatchFd(api->GetEventLoop(), fd);
    SocketTcpClose(fd);
    ctx->handle = nullptr;
  }
  SocketContextFree(ctx);
  api->SetAttr(api, args[0].value.objVal, kCtxKey, api->MakeVoid());

  return api->MakeVoid();
}

// ========== TCP Server (Listen) ==========

static void OnClientReadEvent(void *ctxVoid, int fd, uint32_t events) {
  (void)ctxVoid;
  (void)events;
  char buf[4096];
  int n = (int)read(fd, buf, sizeof(buf));
  if (n > 0) {
    ssize_t written = write(fd, buf, (size_t)n);
    if (written < 0) {
      close(fd);
    }
  } else {
    close(fd);
  }
}

static void OnTcpAcceptEvent(void *ctxVoid, int listenFd, uint32_t events) {
  (void)events;
  struct sockaddr_in clientAddr;
  socklen_t addrlen = sizeof(clientAddr);
  int clientFd = accept(listenFd, (struct sockaddr *)&clientAddr, &addrlen);
  if (clientFd < 0) return;

  int flags = fcntl(clientFd, F_GETFL, 0);
  fcntl(clientFd, F_SETFL, flags | O_NONBLOCK);

  auto *api = static_cast<LangModuleApi *>(ctxVoid);
  int ret = api->WatchFd(api->GetEventLoop(), clientFd, LANG_EVENT_READ,
                          OnClientReadEvent, nullptr);
  if (ret != 0) {
    close(clientFd);
  }
}

LangSlot SocketTcpListen(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  int fd = SocketTcpListen(host, port);
  if (fd < 0) {
    return api->MakeVoid();
  }

  int ret = api->WatchFd(api->GetEventLoop(), fd, LANG_EVENT_READ,
                          OnTcpAcceptEvent, api);
  if (ret != 0) {
    close(fd);
    return api->MakeVoid();
  }

  return api->MakePtr(reinterpret_cast<void *>(static_cast<intptr_t>(fd)));
}

// ========== UDP ==========

static void OnUdpReadEvent(void *ctxVoid, int fd, uint32_t events) {
  (void)events;
  SocketContext *ctx = static_cast<SocketContext *>(ctxVoid);
  if (ctx == nullptr) return;

  auto *api = static_cast<LangModuleApi *>(ctx->alangApi);

  struct sockaddr_in peerAddr;
  socklen_t addrlen = sizeof(peerAddr);
  char buf[65535];
  int n = (int)recvfrom(fd, buf, sizeof(buf), 0,
                         (struct sockaddr *)&peerAddr, &addrlen);
  if (n < 0) return;

  char *dataCopy = (char *)malloc((size_t)n + 1);
  if (dataCopy == nullptr) {
    if (ctx->resultStr != nullptr) {
      free((void *)ctx->resultStr);
      ctx->resultStr = nullptr;
    }
    if (ctx->peerHost != nullptr) {
      free((void *)ctx->peerHost);
      ctx->peerHost = nullptr;
    }
    ctx->resultInt = 0;
    ctx->resultPort = 0;
    api->CoroUnblock(api, ctx->alangCoro, ctx);
    api->StopEventLoop(api->GetEventLoop());
    return;
  }
  memcpy(dataCopy, buf, (size_t)n);
  dataCopy[n] = '\0';

  if (ctx->resultStr != nullptr) {
    free((void *)ctx->resultStr);
  }
  if (ctx->peerHost != nullptr) {
    free((void *)ctx->peerHost);
  }

  ctx->resultStr = dataCopy;
  ctx->resultInt = n;
  ctx->resultPort = ntohs(peerAddr.sin_port);

  char peerHost[64];
  inet_ntop(AF_INET, &peerAddr.sin_addr, peerHost, sizeof(peerHost));
  ctx->peerHost = strdup(peerHost);

  api->CoroUnblock(api, ctx->alangCoro, ctx);
  api->StopEventLoop(api->GetEventLoop());
}

LangSlot SocketUdpBind(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  SocketContext *ctx = SocketContextNew();
  ctx->alangCoro = nullptr;
  ctx->alangApi = api;
  ctx->resultStr = nullptr;
  ctx->peerHost = nullptr;

  int fd = SocketUdpBind(host, port);
  if (fd < 0) {
    SocketContextFree(ctx);
    return api->MakeVoid();
  }

  ctx->handle = reinterpret_cast<void *>(static_cast<intptr_t>(fd));

  int ret = api->WatchFd(api->GetEventLoop(), fd, LANG_EVENT_READ,
                          OnUdpReadEvent, ctx);
  if (ret != 0) {
    close(fd);
    SocketContextFree(ctx);
    return api->MakeVoid();
  }

  return api->MakePtr(ctx);
}

LangSlot SocketUdpSendto(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 4 || args[0].type != LANG_SLOT_PTR || args[1].type != LANG_SLOT_STRING ||
      args[2].type != LANG_SLOT_STRING || args[3].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  SocketContext *ctx = static_cast<SocketContext *>(args[0].value.ptrVal);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeInt(-1);
  }

  const char *data = args[1].value.strVal;
  int len = (int)strlen(data);
  const char *host = args[2].value.strVal;
  int port = (int)args[3].value.intVal;

  int fd = static_cast<int>(reinterpret_cast<intptr_t>(ctx->handle));
  int sent = SocketUdpSendto(fd, data, len, host, port);
  return api->MakeInt(sent);
}

LangSlot SocketUdpRecvfrom(LangModuleApi *api, LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->resumeContext);
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      free((void *)ctx->resultStr);
      ctx->resultStr = nullptr;
      return result;
    }
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }

  ctx = static_cast<SocketContext *>(args[0].value.ptrVal);
  if (ctx == nullptr || ctx->handle == nullptr) {
    return api->MakeVoid();
  }

  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

LangSlot SocketUdpClose(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }

  SocketContext *ctx = static_cast<SocketContext *>(args[0].value.ptrVal);
  if (ctx == nullptr) {
    return api->MakeVoid();
  }

  if (ctx->handle != nullptr) {
    int fd = static_cast<int>(reinterpret_cast<intptr_t>(ctx->handle));
    api->UnwatchFd(api->GetEventLoop(), fd);
    SocketUdpClose(fd);
    ctx->handle = nullptr;
  }

  SocketContextFree(ctx);
  return api->MakeVoid();
}

// ========== DNS ==========

static void OnDnsResolved(void *ctxPtr, const char *result) {
  SocketContext *ctx = static_cast<SocketContext *>(ctxPtr);
  if (ctx == nullptr) return;

  auto *api = static_cast<LangModuleApi *>(ctx->alangApi);

  if (result != nullptr) {
    ctx->resultStr = strdup(result);
  } else {
    ctx->resultStr = nullptr;
  }

  api->CoroUnblock(api, ctx->alangCoro, ctx);
  api->StopEventLoop(api->GetEventLoop());
}

LangSlot SocketDnsResolve(LangModuleApi *api, LangSlot *args, int argc) {
  SocketContext *ctx = static_cast<SocketContext *>(api->resumeContext);
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      free((void *)ctx->resultStr);
      ctx->resultStr = nullptr;
      SocketContextFree(ctx);
      return result;
    }
    SocketContextFree(ctx);
    return api->MakeString("");
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *hostname = args[0].value.strVal;

  ctx = SocketContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->resultStr = nullptr;

  SocketDnsResolve(hostname, api, OnDnsResolved, ctx);

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}
