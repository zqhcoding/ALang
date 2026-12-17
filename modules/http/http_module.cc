#include "http_adapter.h"
#include "blocking_queue.h"
#include "http_hv.h"
#include "lang_module.h"

#include <hv/hlog.h>
#include <hv/hssl.h>
#include <cstdlib>
#include <cstring>

// Named parameters for HTTP client functions. Registered via RegisterFunction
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
  {"get", (LangNativeFunc)HttpGet, 5, kHttpGetArgNames},
  {"post", (LangNativeFunc)HttpPost, 8, kHttpPostArgNames},
  {"put", (LangNativeFunc)HttpPut, 7, kHttpBodyArgNames},
  {"delete", (LangNativeFunc)HttpDelete, 6, kHttpNoBodyArgNames},
  {"patch", (LangNativeFunc)HttpPatch, 7, kHttpBodyArgNames},
  {"head", (LangNativeFunc)HttpHead, 6, kHttpNoBodyArgNames},
  {"options", (LangNativeFunc)HttpOptions, 6, kHttpNoBodyArgNames},
  {"request", (LangNativeFunc)HttpRequest, 8, kHttpRequestArgNames},
  {"server", (LangNativeFunc)HttpServerNew, 5, kHttpServerNewArgNames},
  {"staticFile", (LangNativeFunc)HttpStaticFile, 2, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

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
    hloge("[HttpModule] init failed: API version mismatch (got %d, expected %d)", api->version,
          LANG_MODULE_API_VERSION);
    return -1;
  }

  HttpInitSslDefaults();

  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the submitting
  // executor, and those blocking syscalls must be registered quiescent for
  // the GC safepoint quorum (no-op on pool worker threads).
  if (api->Vm(api)->BeginNativeWait != nullptr && api->Vm(api)->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->Vm(api)->BeginNativeWait(api);
      },
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->Vm(api)->EndNativeWait(api);
      },
      api);
  }

  // Sweep unconsumed worker-result marshals AND close live servers at VM
  // shutdown (ReleaseAll). The chained finalizer lives in the adapter.
  api->RegisterObjectMethod(api, api->Module(api), "__finalize", (LangNativeFunc)HttpModuleFinalize, 0, nullptr);

  api->RegisterFunctions(api, kHttpFunctions);

  hlogi("[HttpModule] init");
  hlogd("[HttpModule] registered 10 functions");

  return 0;
}
