#include "http_hv.h"

#include <hv/hlog.h>
#include <hv/HttpClient.h>
#include <hv/HttpMessage.h>
#include <hv/HttpServer.h>

#include <cstdlib>
#include <cstring>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <string>
#include <vector>
#include <map>
#include <chrono>

struct HttpMarshalCtx {
  LangModuleApi *api;
  HttpHvCallback userCb;
  void *userCtx;
  HttpHvResult *result;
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

static http_client_t *s_httpClient = nullptr;

static void HttpHvDoAsync(const char *method, const char *url,
                           const char *body, int bodyLen,
                           HttpHvHeader *headers, int numHeaders,
                           LangModuleApi *api,
                           HttpHvCallback cb, void *ctx) {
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

  auto *marshal = new HttpMarshalCtx{api, cb, ctx, nullptr};

  if (s_httpClient == nullptr) {
    s_httpClient = http_client_new();
  }
  http_client_send_async(s_httpClient, req, [marshal](HttpResponsePtr resp) {
    auto *result = (HttpHvResult *)calloc(1, sizeof(HttpHvResult));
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

    marshal->api->PostEventLoopCallback(marshal->api->GetEventLoop(), HttpMarshalCallback, marshal);
  });
}

void HttpHvGetAsync(const char *url, LangModuleApi *api,
                     HttpHvCallback cb, void *ctx) {
  HttpHvDoAsync("GET", url, nullptr, 0, nullptr, 0, api, cb, ctx);
}

void HttpHvPostAsync(const char *url, const char *body, int bodyLen,
                      HttpHvHeader *headers, int numHeaders,
                      LangModuleApi *api,
                      HttpHvCallback cb, void *ctx) {
  HttpHvDoAsync("POST", url, body, bodyLen, headers, numHeaders, api, cb, ctx);
}

// ========== Common server base (type tag for HttpHvClose dispatch) ==========

enum { kServerTypeWrapper = 0, kServerTypeQueue = 1 };

struct HttpServerBase {
  int type_;
};

struct HttpServerWrapper : HttpServerBase {
  HttpServerWrapper() { type_ = kServerTypeWrapper; }
  hv::HttpServer *server;
  HttpService *service;
};

void *HttpHvServeDir(const char *host, int port,
                      const char *dir) {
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

void *HttpHvServe(const char *host, int port,
                   HttpHvRoute *routes, int numRoutes) {
  auto *service = new HttpService();

  if (numRoutes > 0 && routes != nullptr) {
    for (int i = 0; i < numRoutes; ++i) {
      std::string path(routes[i].path);
      std::string body(routes[i].body);
      service->GET(path.c_str(), [body](HttpRequest *req, HttpResponse *resp) {
        (void)req;
        resp->body = body;
        return 200;
      });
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

// ========== Queue-mode server ==========

struct HttpQueueRequest {
  int id;
  std::string method;
  std::string path;
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
  std::mutex mtx;
  std::condition_variable cv;
  bool responseReady{false};
  int statusCode{200};
  std::string responseBody;
  std::string contentType;
};

struct HttpQueueServer : HttpServerBase {
  HttpQueueServer() { type_ = kServerTypeQueue; }
  hv::HttpServer *server;
  HttpService *service;
  std::mutex mtx;
  std::condition_variable cv;
  std::queue<HttpQueueRequest *> pendingRequests;
  std::atomic<bool> running{true};
  int nextId{1};
  void (*wakeupCb)(void *ctx){nullptr};
  void *wakeupCtx{nullptr};
};

void *HttpHvServeQueue(const char *host, int port,
                        void (*wakeupCb)(void *ctx), void *wakeupCtx) {
  auto *qs = new HttpQueueServer();
  qs->wakeupCb = wakeupCb;
  qs->wakeupCtx = wakeupCtx;

  qs->service = new HttpService();

  auto handlerFactory = [qs](HttpRequest *hvReq, HttpResponse *hvResp) -> int {
    if (!qs->running) return 404;

    auto *req = new HttpQueueRequest();
    {
      std::lock_guard<std::mutex> lock(qs->mtx);
      req->id = qs->nextId++;
    }
    req->method = hvReq->method == HTTP_POST ? "POST" : "GET";
    req->path = hvReq->path;
    req->body = hvReq->body;

    for (auto &[name, value] : hvReq->headers) {
      req->headers.emplace_back(name, value);
    }

    {
      std::lock_guard<std::mutex> lock(qs->mtx);
      qs->pendingRequests.push(req);
    }

    if (qs->wakeupCb != nullptr) {
      qs->wakeupCb(qs->wakeupCtx);
    }

    // Wait for response with short polling loop to allow clean shutdown
    {
      std::unique_lock<std::mutex> lock(req->mtx);
      while (qs->running && !req->responseReady) {
        req->cv.wait_for(lock, std::chrono::milliseconds(100));
      }
    }

    if (!qs->running && !req->responseReady) {
      delete req;
      return 503;
    }

    hvResp->body = req->responseBody;
    if (!req->contentType.empty()) {
      hvResp->SetContentType(req->contentType.c_str());
    }
    int status = req->responseReady ? req->statusCode : 503;

    delete req;
    return status;
  };

  qs->service->GET("/{path}", handlerFactory);
  qs->service->POST("/{path}", handlerFactory);
  qs->service->PUT("/{path}", handlerFactory);

  qs->server = new hv::HttpServer(qs->service);
  qs->server->setHost(host);
  qs->server->setPort(port);
  qs->server->setThreadNum(1);

  int ret = qs->server->start();
  if (ret != 0) {
    delete qs->server;
    delete qs->service;
    delete qs;
    return nullptr;
  }

  return (void *)qs;
}

HttpQueueRequest *HttpHvDequeueRequest(void *server) {
  auto *qs = static_cast<HttpQueueServer *>(server);
  std::lock_guard<std::mutex> lock(qs->mtx);
  if (qs->pendingRequests.empty()) {
    return nullptr;
  }
  auto *req = qs->pendingRequests.front();
  qs->pendingRequests.pop();
  return req;
}

const char *HttpHvRequestMethod(HttpQueueRequest *req) {
  return req->method.c_str();
}

const char *HttpHvRequestPath(HttpQueueRequest *req) {
  return req->path.c_str();
}

const char *HttpHvRequestBody(HttpQueueRequest *req) {
  return req->body.c_str();
}

int HttpHvRequestNumHeaders(HttpQueueRequest *req) {
  return (int)req->headers.size();
}

const char *HttpHvRequestHeaderName(HttpQueueRequest *req, int i) {
  if (i < 0 || (size_t)i >= req->headers.size()) return nullptr;
  return req->headers[(size_t)i].first.c_str();
}

const char *HttpHvRequestHeaderValue(HttpQueueRequest *req, int i) {
  if (i < 0 || (size_t)i >= req->headers.size()) return nullptr;
  return req->headers[(size_t)i].second.c_str();
}

void HttpHvRespondRequest(HttpQueueRequest *req,
                           int statusCode, const char *body,
                           const char *contentType) {
  std::lock_guard<std::mutex> lock(req->mtx);
  req->statusCode = statusCode;
  if (body != nullptr) {
    req->responseBody = body;
  }
  if (contentType != nullptr) {
    req->contentType = contentType;
  }
  req->responseReady = true;
  req->cv.notify_one();
}

void HttpHvClose(void *server) {
  if (server == nullptr) return;
  int type = *static_cast<int *>(server);

  if (type == kServerTypeWrapper) {
    auto *w = static_cast<HttpServerWrapper *>(server);
    w->server->stop();
    delete w->server;
    delete w->service;
    delete w;
  } else if (type == kServerTypeQueue) {
    auto *q = static_cast<HttpQueueServer *>(server);
    q->running = false;
    {
      std::lock_guard<std::mutex> lock(q->mtx);
      // Discard pending requests — they'll be freed when their handlers time out
      std::queue<HttpQueueRequest *> empty;
      std::swap(q->pendingRequests, empty);
    }
    q->cv.notify_all();
    q->server->stop();
    delete q->server;
    delete q->service;
    delete q;
  }
}

void HttpHvCleanupClient() {
  if (s_httpClient) {
    http_client_del(s_httpClient);
    s_httpClient = nullptr;
  }
}
