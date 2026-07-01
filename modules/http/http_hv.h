#ifndef __HTTP_HV_H__
#define __HTTP_HV_H__

#include "http_context.h"
#include "lang_module.h"
#include <stdint.h>

#ifndef AL_API
#ifdef _WIN32
#define AL_API __declspec(dllexport)
#else
#define AL_API __attribute__((visibility("default")))
#endif
#endif

struct HttpHvResult {
  int status;
  char *body;
  int bodyLen;
};

typedef void (*HttpHvCallback)(void *ctx, HttpHvResult *result);

void HttpHvGetAsync(const char *url, LangModuleApi *api, HttpHvCallback cb, void *ctx);

struct HttpHvHeader {
  const char *name;
  const char *value;
};

void HttpHvPostAsync(const char *url, const char *body, int bodyLen,
                      HttpHvHeader *headers, int numHeaders,
                      LangModuleApi *api, HttpHvCallback cb, void *ctx);

struct HttpHvRoute {
  const char *path;
  const char *body;
};

void *HttpHvServe(const char *host, int port,
                   HttpHvRoute *routes, int numRoutes);

void *HttpHvServeDir(const char *host, int port,
                      const char *dir);

void HttpHvClose(void *server);

void HttpHvCleanupClient(void);

#endif
