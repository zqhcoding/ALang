#include "http_adapter.h"
#include "http_hv.h"

#include <hv/hlog.h>

#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>

static void HttpResumeCoro(void *api, void *hf, void *ioContext) {
  auto *alangApi = static_cast<LangModuleApi *>(api);
  alangApi->CoroUnblock(alangApi, hf, ioContext);
  alangApi->StopEventLoop(alangApi->GetEventLoop());
}

static void HttpOnResponse(void *ctxPtr, HttpHvResult *result) {
  HttpContext *ctx = (HttpContext *)ctxPtr;
  if (ctx == nullptr) return;

  if (result != nullptr && result->body != nullptr) {
    ctx->resultStr = result->body;
    result->body = nullptr;
    ctx->resultInt = result->bodyLen;
    ctx->resultType = 3;

    hlogi("[HTTP] <<< status=%d bodyLen=%d", result->status, result->bodyLen);
    if (result->bodyLen == 0) {
      hlogw("[HTTP] Empty body! status=%d", result->status);
    }
  } else {
    ctx->resultStr = nullptr;
    ctx->resultType = 0;

    if (result != nullptr) {
      hloge("[HTTP] <<< status=%d (body is null)", result->status);
    } else {
      hloge("[HTTP] <<< result is null (request failed or timed out)");
    }
  }

  auto *api = (LangModuleApi *)ctx->alangApi;
  HttpResumeCoro(api, ctx->alangCoro, ctx);
}

LangSlot HttpGet(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      HttpContextFree(ctx);
      return result;
    }
    HttpContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *url = args[0].value.strVal;

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  HttpHvGetAsync(url, api, HttpOnResponse, ctx);

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

LangSlot HttpPost(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      HttpContextFree(ctx);
      return result;
    }
    HttpContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  const char *url = args[0].value.strVal;
  const char *postBody = args[1].value.strVal;
  int postLen = (int)strlen(postBody);

  std::vector<HttpHvHeader> headers;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[2],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *headers = static_cast<std::vector<HttpHvHeader> *>(userCtx);
          headers->push_back({key->value.strVal, val->value.strVal});
        }
        return 0;
      },
      &headers);
  }

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  HttpHvPostAsync(url, postBody, postLen, headers.data(), (int)headers.size(), api, HttpOnResponse, ctx);

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

LangSlot HttpServe(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  if (argc >= 3 && args[2].type == LANG_SLOT_STRING) {
    void *server = HttpHvServeDir(host, port, args[2].value.strVal);
    if (server == nullptr) {
      return api->MakeVoid();
    }
    return api->MakePtr(server);
  }

  std::vector<HttpHvRoute> routes;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[2],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *routes = static_cast<std::vector<HttpHvRoute> *>(userCtx);
          routes->push_back({key->value.strVal, val->value.strVal});
        }
        return 0;
      },
      &routes);
  }

  void *server = HttpHvServe(host, port, routes.data(), (int)routes.size());
  if (server == nullptr) {
    return api->MakeVoid();
  }

  return api->MakePtr(server);
}

LangSlot HttpListenAndServe(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    if (ctx->handle != nullptr) {
      HttpHvClose(ctx->handle);
      ctx->handle = nullptr;
    }
    HttpContextFree(ctx);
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

  void *server = HttpHvServeDir(host, port, dir);
  if (server == nullptr) {
    return api->MakeVoid();
  }

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->handle = server;

  api->CoroBlock(api, ctx);
  return api->MakeVoid();
}

LangSlot HttpClose(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid();
  }

  if (args[0].type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  void *server = args[0].value.ptrVal;

  HttpHvClose(server);
  return api->MakeVoid();
}
