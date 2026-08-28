#include "http_adapter.h"
#include "http_hv.h"
#include "lang_module.h"

#include <hv/hlog.h>
#include <cstdlib>

// Named parameters for HTTP client functions. Registered via RegisterFunctionN
// so callers can use keyword arguments (e.g. http.get(url, timeout=20)).
static const char *const kHttpGetArgNames[] = {"url", "timeout", "connectTimeout"};
static const char *const kHttpPostArgNames[] = {"url", "body", "headers", "chunkCb", "timeout", "connectTimeout"};
static const char *const kHttpBodyArgNames[] = {"url", "body", "headers", "timeout", "connectTimeout"};
static const char *const kHttpNoBodyArgNames[] = {"url", "headers", "timeout", "connectTimeout"};

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef ENABLE_LIBHV_LOG
  hlog_set_file("libhttp");
  const char *httpLog = getenv("AL_HTTP_LOG");
  if (httpLog != nullptr && httpLog[0] != '\0') {
    int level = atoi(httpLog);
    hlog_set_level(level);
  } else {
    hlog_disable();
  }
#else
  hlog_disable();
#endif
  if (api->version != LANG_MODULE_API_VERSION) {
    hloge("[HttpModule] init failed: API version mismatch (got %d, expected %d)", api->version, LANG_MODULE_API_VERSION);
    return -1;
  }

  api->RegisterFunctionN(api, "get", (LangNativeFunc)HttpGet, 3, kHttpGetArgNames);
  api->RegisterFunctionN(api, "post", (LangNativeFunc)HttpPost, 6, kHttpPostArgNames);
  api->RegisterFunctionN(api, "put", (LangNativeFunc)HttpPut, 5, kHttpBodyArgNames);
  api->RegisterFunctionN(api, "delete", (LangNativeFunc)HttpDelete, 4, kHttpNoBodyArgNames);
  api->RegisterFunctionN(api, "patch", (LangNativeFunc)HttpPatch, 5, kHttpBodyArgNames);
  api->RegisterFunctionN(api, "head", (LangNativeFunc)HttpHead, 4, kHttpNoBodyArgNames);
  api->RegisterFunctionN(api, "options", (LangNativeFunc)HttpOptions, 4, kHttpNoBodyArgNames);
  api->RegisterFunction(api, "serve", (LangNativeFunc)HttpServe, 3);
  api->RegisterFunction(api, "listenAndServe", (LangNativeFunc)HttpListenAndServe, 3);
  api->RegisterFunction(api, "close", (LangNativeFunc)HttpClose, 1);
  api->RegisterFunction(api, "streamWrite", (LangNativeFunc)HttpStreamWrite, 1);
  api->RegisterFunction(api, "streamEnd", (LangNativeFunc)HttpStreamEnd, 0);

  hlogi("[HttpModule] init");
  hlogd("[HttpModule] registered 12 functions");

  return 0;
}
