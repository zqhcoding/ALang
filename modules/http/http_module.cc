#include "http_adapter.h"
#include "blocking_queue.h"
#include "http_hv.h"
#include "lang_module.h"
#include <hv/hlog.h>
#include <hv/hssl.h>
#include <cstdlib>
#include <cstring>
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
// Named parameters for HTTP client functions. Registered with parameter names
// so callers can use keyword arguments (e.g. http.get(url, timeout=20)).
static const char *const kHttpGetArgNames[] = {"url", "timeout", "connectTimeout", "verify", "caBundle"};
static const char *const kHttpPostArgNames[] = {"url",     "body",           "headers", "chunkCb",
                                                "timeout", "connectTimeout", "verify",  "caBundle"};
static const char *const kHttpBodyArgNames[] = {"url",    "body",    "headers", "timeout", "connectTimeout",
                                                "verify", "caBundle"};
static const char *const kHttpNoBodyArgNames[] = {"url", "headers", "timeout", "connectTimeout", "verify", "caBundle"};
static const char *const kHttpRequestArgNames[] = {"method",         "url",    "body",    "headers", "timeout",
                                                   "connectTimeout", "verify", "caBundle"};
// TLS default: create the module-global SSL context with
// certificate verification ON so every https:// request validates the server
// chain against the system trust store unless the request opts out via
// verify=false / caBundle. libhv's lazy hssl_ctx_instance() would otherwise
// build an unverified context (VERIFY_NONE).
static void HttpInitSslDefaults() {
  // hssl_ctx_instance() would lazily build an UNVERIFIED context, so check
  // the exported global directly: only initialize when nothing else did.
  if (g_ssl_ctx != nullptr) {
    hlogw("[HttpModule] SSL context already initialized; verify-on default skipped");
    return;
  }
  hssl_ctx_opt_t opt;
  memset(&opt, 0, sizeof(opt));
  opt.endpoint = HSSL_CLIENT;
  opt.verify_peer = 1;
  hssl_ctx_init(&opt);
}
static const char *const kHttpServerNewArgNames[] = {"host", "port", "handler", "cert", "key"};
static const LangFunctionReg kHttpFunctions[] = {
  LANG_FUNC("get", (LangNativeFunc)HttpGet, nullptr, 5, kHttpGetArgNames),
  LANG_FUNC("post", (LangNativeFunc)HttpPost, nullptr, 8, kHttpPostArgNames),
  LANG_FUNC("put", (LangNativeFunc)HttpPut, nullptr, 7, kHttpBodyArgNames),
  LANG_FUNC("delete", (LangNativeFunc)HttpDelete, nullptr, 6, kHttpNoBodyArgNames),
  LANG_FUNC("patch", (LangNativeFunc)HttpPatch, nullptr, 7, kHttpBodyArgNames),
  LANG_FUNC("head", (LangNativeFunc)HttpHead, nullptr, 6, kHttpNoBodyArgNames),
  LANG_FUNC("options", (LangNativeFunc)HttpOptions, nullptr, 6, kHttpNoBodyArgNames),
  LANG_FUNC("request", (LangNativeFunc)HttpRequest, nullptr, 8, kHttpRequestArgNames),
  LANG_FUNC("server", (LangNativeFunc)HttpServerNew, nullptr, 5, kHttpServerNewArgNames),
  LANG_FUNC("staticFile", (LangNativeFunc)HttpStaticFile, nullptr, 2, nullptr),
  LANG_FUNC_END,
};
static int ModuleInit(LangModuleApi *api) {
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
    hloge("[HttpModule] init failed: API version mismatch (got %d, expected %d)", api->version,
          LANG_MODULE_API_VERSION);
    return -1;
  }
  HttpInitSslDefaults();
  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the submitting
  // executor, and those blocking syscalls must be registered quiescent for
  // the GC safepoint quorum (no-op on pool worker threads).
  if (api->vm->BeginNativeWait != nullptr && api->vm->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->vm->BeginNativeWait(api);
      },
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->vm->EndNativeWait(api);
      },
      api);
  }
  // Sweep unconsumed worker-result marshals AND close live servers at VM
  // shutdown (ReleaseAll). The chained finalizer lives in the adapter.
  api->Set(api, api->Module(api), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, (LangNativeFunc)HttpModuleFinalize, nullptr, 0, nullptr), LANG_SET_PUT);
  if (LANG_REGISTER_FUNCTIONS(api, kHttpFunctions)) {
    return 1;
  }
  hlogi("[HttpModule] init");
  hlogd("[HttpModule] registered 10 functions");
  return 0;
}
LANG_MODULE_ENTRY(ModuleInit);
