#include "http_adapter.h"
#include "http_hv.h"
#include "lang_module.h"

#include <hv/hlog.h>
#include <cstdlib>

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef ENABLE_LIBHV_LOG
  hlog_set_file("libhv");
  const char *netLog = getenv("AL_NET_LOG");
  if (netLog != nullptr && netLog[0] != '\0') {
    int level = atoi(netLog);
    hlog_set_level(level);
  } else {
    hlog_disable();
  }
#else
  hlog_disable();
#endif
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "get", (LangNativeFunc)HttpGet, 1);
  api->RegisterFunction(api, "post", (LangNativeFunc)HttpPost, 3);
  api->RegisterFunction(api, "put", (LangNativeFunc)HttpPut, 3);
  api->RegisterFunction(api, "delete", (LangNativeFunc)HttpDelete, 2);
  api->RegisterFunction(api, "patch", (LangNativeFunc)HttpPatch, 3);
  api->RegisterFunction(api, "head", (LangNativeFunc)HttpHead, 2);
  api->RegisterFunction(api, "options", (LangNativeFunc)HttpOptions, 2);
  api->RegisterFunction(api, "serve", (LangNativeFunc)HttpServe, 3);
  api->RegisterFunction(api, "listenAndServe", (LangNativeFunc)HttpListenAndServe, 3);
  api->RegisterFunction(api, "close", (LangNativeFunc)HttpClose, 1);
  api->RegisterFunction(api, "streamWrite", (LangNativeFunc)HttpStreamWrite, 1);
  api->RegisterFunction(api, "streamEnd", (LangNativeFunc)HttpStreamEnd, 0);

  // Register cleanup to run BEFORE hv_destroy_default_logger (atexit inverse order),
  // so that any hlogi() calls during http cleanup see the logger with SILENT level
  // and do NOT create libhv.YYYYMMDD.log unexpectedly.
  atexit(HttpHvCleanupClient);

  return 0;
}
