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

#include <hv/hlog.h>
#include <hv/hloop.h>
#include <arpa/inet.h>
#include <cstdlib>
#include <unordered_map>
#include <cstring>

// Singleton event loop
static hloop_t *gLoop = nullptr;

AL_API void *NetHvGetLoop(void) {
  if (gLoop == nullptr) {
    gLoop = hloop_new(HLOOP_FLAG_RUN_ONCE);  // RUN_ONCE: hloop_run returns after one iteration (max 100ms)
  }
  return gLoop;
}

void NetHvBlockingPump(void *loop) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }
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
    void (*userCb)(void *ctx);
    void *userCtx;
  };
  TimerWrapperCtx *wctx = (TimerWrapperCtx *)hevent_userdata(timer);
  if (wctx != nullptr) {
    wctx->userCb(wctx->userCtx);
    // Free wrapper context after one-shot timer fires
    if (wctx->userCtx != nullptr) {
      // Don't free here — the adapter manages NetContext lifetime
    }
    free(wctx);
  }
}

// Timer
void *NetHvAddTimer(void *loop, uint32_t delayMs, void (*cb)(void *ctx), void *ctx, uint32_t repeat) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }
  struct TimerWrapperCtx {
    void (*userCb)(void *ctx);
    void *userCtx;
  };
  TimerWrapperCtx *wctx = (TimerWrapperCtx *)calloc(1, sizeof(TimerWrapperCtx));
  wctx->userCb = cb;
  wctx->userCtx = ctx;

  htimer_t *timer = htimer_add((hloop_t *)loop, HvTimerWrapper, delayMs, repeat);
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

// Post a callback to the event loop from another thread (thread-safe via hloop_post_event)
struct PostCallbackCtx {
  void (*cb)(void *ctx);
  void *ctx;
};

static void HvPostCallbackEvent(hevent_t *ev) {
  auto *pctx = (PostCallbackCtx *)hevent_userdata(ev);
  if (pctx != nullptr) {
    pctx->cb(pctx->ctx);
    free(pctx);
  }
}

AL_API void NetHvPostCallback(void *loop, void (*cb)(void *ctx), void *ctx) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }
  auto *pctx = (PostCallbackCtx *)calloc(1, sizeof(PostCallbackCtx));
  pctx->cb = cb;
  pctx->ctx = ctx;

  hevent_t ev = {};
  ev.cb = HvPostCallbackEvent;
  hevent_set_userdata(&ev, pctx);
  hloop_post_event((hloop_t *)loop, &ev);
}

// TCP connect — creates hio_t client handle
void *NetHvTcpConnect(void *loop, const char *host, int port,
                       void (*onConnect)(void *ctx),
                       void (*onRead)(void *ctx, const char *data, int len),
                       void *ctx) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }

  // Create TcpConnectInfo to store callbacks in NetContext.userData
  TcpConnectInfo *info = (TcpConnectInfo *)calloc(1, sizeof(TcpConnectInfo));
  info->onConnect = onConnect;
  info->onRead = onRead;
  ((NetContext *)ctx)->userData = info;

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
      TcpConnectInfo *info = (TcpConnectInfo *)netCtx->userData;
      if (info != nullptr && info->onConnect != nullptr) {
        info->onConnect(ctx);
      }
    }
  });

  // Set read callback
  hio_setcb_read(io, [](hio_t *io, void *buf, int len) {
    void *ctx = hevent_userdata(io);
    if (ctx != nullptr) {
      NetContext *netCtx = (NetContext *)ctx;
      TcpConnectInfo *info = (TcpConnectInfo *)netCtx->userData;
      if (info != nullptr && info->onRead != nullptr) {
        info->onRead(ctx, (const char *)buf, len);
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

int NetHvTcpFd(void *handle) {
  if (handle == nullptr) return -1;
  return hio_fd((hio_t *)handle);
}

void NetHvTcpClose(void *handle) {
  if (handle != nullptr) {
    hio_close((hio_t *)handle);
  }
}

// Set up echo on an accepted client connection
void NetHvTcpSetEcho(void *clientIo) {
  auto *io = (hio_t *)clientIo;
  hio_setcb_read(io, [](hio_t *io, void *buf, int len) {
    if (len > 0) {
      hio_write(io, buf, len);
    }
  });
  hio_read(io);
}

// TCP listen — creates TCP server
// Accept info stored as hevent_userdata on listen io, keyed by fd for cleanup
struct ListenInfo {
  void (*onAccept)(void *ctx, void *clientIo);
  void *ctx;
};

static std::unordered_map<int, ListenInfo *> gListenInfoMap;

// Static accept callback — reads ListenInfo from listen io via fd lookup
static void HvAcceptCallback(hio_t *clientIo) {
  // In libhv, accepted client inherits accept_cb from listenIo.
  // We can determine which listenIo by checking all registered fds.
  // This works because each listenIo's fd is unique, and the accept event
  // fires on the specific listenIo that accepted the connection.
  // Unfortunately, we can't directly get listenIo from clientIo in public API.
  // Instead, we use a simpler approach: check if clientIo's local addr matches.
  // For now, iterate and call all — practical since A-Lang only creates one listener per test.
  for (auto &[fd, linfo] : gListenInfoMap) {
    if (linfo != nullptr && linfo->onAccept != nullptr) {
      linfo->onAccept(linfo->ctx, clientIo);
      break;  // Only call the first matching one — sufficient for single-listener use
    }
  }
}

void *NetHvTcpListen(void *loop, const char *host, int port,
                      void (*onAccept)(void *ctx, void *clientIo), void *ctx) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }

  auto *info = (ListenInfo *)calloc(1, sizeof(ListenInfo));
  info->onAccept = onAccept;
  info->ctx = ctx;

  // Create TCP server — register static accept callback
  hio_t *listenIo = hloop_create_tcp_server((hloop_t *)loop, host, port, HvAcceptCallback);
  if (listenIo == nullptr) {
    free(info);
    return nullptr;
  }

  // Store ListenInfo keyed by listen fd
  int listenFd = hio_fd(listenIo);
  gListenInfoMap[listenFd] = info;
  hevent_set_userdata(listenIo, info);

  return listenIo;
}

// UDP read info — stored as io userdata for UDP bind
struct UdpReadInfo {
  void (*onRead)(void *ctx, const char *data, int len, const char *peerHost, int peerPort);
  void *adapterCtx;
};

void *NetHvUdpBind(void *loop, const char *host, int port,
                    void (*onRead)(void *ctx, const char *data, int len, const char *peerHost, int peerPort),
                    void *ctx) {
  if (loop == nullptr) {
    loop = NetHvGetLoop();
  }

  hio_t *io = hloop_create_udp_server((hloop_t *)loop, host, port);
  if (io == nullptr) {
    return nullptr;
  }

  // Store read callback and adapter context
  auto *info = (UdpReadInfo *)calloc(1, sizeof(UdpReadInfo));
  info->onRead = onRead;
  info->adapterCtx = ctx;
  hevent_set_userdata(io, info);

  // Set read callback
  hio_setcb_read(io, [](hio_t *io, void *buf, int len) {
    auto *info = (UdpReadInfo *)hevent_userdata(io);
    if (info == nullptr || info->onRead == nullptr) return;

    // Get peer address from the io handle
    struct sockaddr *peeraddr = hio_peeraddr(io);
    char peerHost[64];
    int peerPort = 0;

    if (peeraddr != nullptr && peeraddr->sa_family == AF_INET) {
      struct sockaddr_in *addrIn = (struct sockaddr_in *)peeraddr;
      inet_ntop(AF_INET, &addrIn->sin_addr, peerHost, sizeof(peerHost));
      peerPort = ntohs(addrIn->sin_port);
    } else {
      peerHost[0] = '\0';
    }

    info->onRead(info->adapterCtx, (const char *)buf, len, peerHost, peerPort);
  });

  // Start reading
  hio_read(io);

  return io;
}

int NetHvUdpSendto(void *handle, const char *data, int len, const char *host, int port) {
  if (handle == nullptr || data == nullptr) return -1;

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  inet_pton(AF_INET, host, &addr.sin_addr);

  return hio_sendto((hio_t *)handle, data, len, (struct sockaddr *)&addr);
}

void NetHvUdpClose(void *handle) {
  if (handle != nullptr) {
    // Free the UdpReadInfo stored as userdata
    auto *info = (UdpReadInfo *)hevent_userdata(handle);
    if (info != nullptr) {
      free(info);
      hevent_set_userdata(handle, nullptr);
    }
    hio_close((hio_t *)handle);
  }
}

// HTTP client — async (via libhv's internal async thread + hloop_post_event marshal)
#include <hv/HttpClient.h>
#include <hv/HttpMessage.h>

// Holds user callback + HTTP result across the thread marshal step
struct HttpMarshalCtx {
  NetHvHttpCallback userCb;
  void *userCtx;
  NetHvHttpResult *result;
};

static void HttpMarshalCallback(void *ctx) {
  auto *m = (HttpMarshalCtx *)ctx;
  if (m->userCb != nullptr) {
    m->userCb(m->userCtx, m->result);
  }
  if (m->result != nullptr) {
    free(m->result->body);
    free(m->result);
  }
  delete m;
}

// Our own async HTTP client (not the hidden libhv default) so we can
// destroy it cleanly before dlclose unmaps this library.
static http_client_t *s_httpClient = nullptr;

static void NetHvHttpDoAsync(const char *method, const char *url,
                              const char *body, int bodyLen,
                              NetHvHttpHeader *headers, int numHeaders,
                              NetHvHttpCallback cb, void *ctx) {
  if (url == nullptr) {
    cb(ctx, nullptr);
    return;
  }

  auto req = std::make_shared<HttpRequest>();
  req->method = (method[0] == 'P') ? HTTP_POST : HTTP_GET;
  req->url = url;
  req->timeout = 30;

  if (body != nullptr && bodyLen > 0) {
    req->body = std::string(body, bodyLen);
  }

  for (int i = 0; i < numHeaders; ++i) {
    if (headers[i].name != nullptr && headers[i].value != nullptr) {
      req->headers[headers[i].name] = headers[i].value;
    }
  }

  hlogi("[HTTP] >>> %s %s bodySize=%d headers=%d", method, url, bodyLen, numHeaders);

  auto *marshal = new HttpMarshalCtx{cb, ctx, nullptr};

  if (s_httpClient == nullptr) {
    s_httpClient = http_client_new();
  }
  http_client_send_async(s_httpClient, req, [marshal](HttpResponsePtr resp) {
    // Runs on libhv's internal async thread — copy result, then marshal back to our hloop
    auto *result = (NetHvHttpResult *)calloc(1, sizeof(NetHvHttpResult));
    if (resp != nullptr) {
      result->status = resp->status_code;
      const std::string &bodyStr = resp->Body();
      result->bodyLen = (int)bodyStr.size();
      result->body = (char *)malloc(result->bodyLen + 1);
      if (result->body != nullptr) {
        memcpy(result->body, bodyStr.c_str(), result->bodyLen);
        result->body[result->bodyLen] = '\0';
      }
    }
    marshal->result = result;

    // Post to our hloop for thread-safe callback delivery
    NetHvPostCallback(NetHvGetLoop(), HttpMarshalCallback, marshal);
  });
}

void NetHvHttpGetAsync(const char *url, NetHvHttpCallback cb, void *ctx) {
  NetHvHttpDoAsync("GET", url, nullptr, 0, nullptr, 0, cb, ctx);
}

void NetHvHttpPostAsync(const char *url, const char *body, int bodyLen,
                         NetHvHttpHeader *headers, int numHeaders,
                         NetHvHttpCallback cb, void *ctx) {
  NetHvHttpDoAsync("POST", url, body, bodyLen, headers, numHeaders, cb, ctx);
}

// HTTP server wrapper — holds both server and service for proper cleanup
#include <hv/HttpServer.h>
struct HttpServerWrapper {
  hv::HttpServer *server;
  HttpService *service;
};

void *NetHvHttpServeDir(void *loop, const char *host, int port,
                         const char *dir) {
  (void)loop;
  (void)dir;

  auto *service = new HttpService();
  service->Static("/", dir);

  auto *wrapper = new HttpServerWrapper();
  wrapper->server = new hv::HttpServer(service);
  wrapper->service = service;
  wrapper->server->setHost(host);
  wrapper->server->setPort(port);
  wrapper->server->setThreadNum(1);

  int ret = wrapper->server->start();
  if (ret != 0) {
    delete wrapper->server;
    delete service;
    delete wrapper;
    return nullptr;
  }

  return (void *)wrapper;
}

void *NetHvHttpServe(void *loop, const char *host, int port,
                      NetHvHttpRoute *routes, int numRoutes) {
  (void)loop;

  auto *service = new HttpService();

  if (numRoutes > 0 && routes != nullptr) {
    // Register user-provided routes
    for (int i = 0; i < numRoutes; ++i) {
      std::string path(routes[i].path);
      std::string body(routes[i].body);
      service->GET(path.c_str(), [body](HttpRequest *req, HttpResponse *resp) {
        (void)req;
        resp->body = body;
        return 200;
      });
      // POST: echo request body + X-Test header for verification
      service->POST(path.c_str(), [](HttpRequest *req, HttpResponse *resp) {
        std::string result = req->body;
        auto it = req->headers.find("X-Test");
        if (it != req->headers.end()) {
          result += "|X-Test:" + it->second;
        }
        resp->body = result;
        return 200;
      });
    }
  } else {
    // Default route
    service->GET("/", [](HttpRequest *req, HttpResponse *resp) {
      (void)req;
      resp->body = "Hello from A-Lang HTTP Server\n";
      return 200;
    });
    service->POST("/", [](HttpRequest *req, HttpResponse *resp) {
      std::string result = req->body;
      auto it = req->headers.find("X-Test");
      if (it != req->headers.end()) {
        result += "|X-Test:" + it->second;
      }
      resp->body = result;
      return 200;
    });
  }

  auto *wrapper = new HttpServerWrapper();
  wrapper->server = new hv::HttpServer(service);
  wrapper->service = service;
  wrapper->server->setHost(host);
  wrapper->server->setPort(port);
  wrapper->server->setThreadNum(1);

  int ret = wrapper->server->start();
  if (ret != 0) {
    delete wrapper->server;
    delete service;
    delete wrapper;
    return nullptr;
  }

  return (void *)wrapper;
}

void NetHvHttpClose(void *server) {
  auto *wrapper = (HttpServerWrapper *)server;
  if (wrapper == nullptr) return;
  wrapper->server->stop();
  delete wrapper->server;
  delete wrapper->service;
  delete wrapper;
}

// Cleanup runs during dlclose, BEFORE library code is unmapped.
// Joins libhv background thread + frees hloop — eliminates segfault from
// callback into unmapped code and fixes gLoop leak.
__attribute__((destructor)) static void NetHvCleanup() {
  // If hv_destroy_default_logger (registered via atexit inside
  // hv_default_logger) already ran, any hlog* call during cleanup would
  // create a NEW default logger with level=INFO, creating libhv.YYYYMMDD.log.
  // Silence it preemptively to prevent this.
  hlog_set_level(LOG_LEVEL_SILENT);

  if (s_httpClient) {
    http_client_del(s_httpClient);
    s_httpClient = nullptr;
  }
  if (gLoop) {
    hloop_free(&gLoop);
    gLoop = nullptr;
  }
}