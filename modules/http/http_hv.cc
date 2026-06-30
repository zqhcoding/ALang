#include "http_hv.h"

#include <hv/hlog.h>
#include <hv/HttpClient.h>
#include <hv/HttpMessage.h>
#include <hv/HttpServer.h>

#include <cstdlib>
#include <cstring>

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

struct HttpServerWrapper {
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

void HttpHvClose(void *server) {
  auto *wrapper = (HttpServerWrapper *)server;
  if (wrapper == nullptr) return;
  wrapper->server->stop();
  delete wrapper->server;
  delete wrapper->service;
  delete wrapper;
}

__attribute__((destructor)) static void HttpHvCleanup() {
  if (s_httpClient) {
    http_client_del(s_httpClient);
    s_httpClient = nullptr;
  }
}
