#include "posix_compat.h"
#include "../common/blocking_queue.h"
#include "../common/coro_completion.h"
#include "http_hv.h"
#include <hv/hlog.h>
#include <hv/HttpClient.h>
#include <hv/HttpMessage.h>
#include <hv/HttpServer.h>
#include <hv/HttpContext.h>
#include <hv/herr.h>
#include <hv/hurl.h>
#include <hv/hssl.h>
#include <hv/hsocket.h>
// The vendored libhv is built with the OpenSSL backend (modules/http
// CMakeLists forces WITH_OPENSSL), so an hssl_ctx_t is an SSL_CTX*. The
// module links OpenSSL::SSL directly and reaches through to the context's
// X509 verify parameters: with SSL_VERIFY_PEER alone OpenSSL validates the
// certificate chain but never compares it against the host the URL names.
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <list>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netdb.h>
#endif
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <string>
#include <vector>
#include <map>
#include <chrono>
#include <thread>
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
struct HttpMarshalCtx {
  LangModuleApi *api;
  HttpHvCallback userCb;
  void *userCtx;
  HttpHvResult *result;
};
// Pending-marshal registry. The worker thread posts an HttpMarshalCtx to the
// event loop and a callback on the VM thread consumes it. When the process
// shuts down (or the waiting coroutine was resumed by another path, e.g. a
// timeout timer) before that callback runs, the ctx and its result used to
// leak. The registry tracks unconsumed ctxs; the module namespace __finalize
// sweep (HttpHvRegisterShutdownSweep) runs during ReleaseAll, when the VM
// thread no longer pumps the loop, so no callback can race the sweep. Worker
// threads only push under the mutex; a worker posting after the sweep still
// leaks its ctx (the detached-worker design is non-joinable by intent) -
// accepted, same rationale as the unreleased dlopen handles.
static std::mutex g_pendingMarshalMutex;
static std::vector<HttpMarshalCtx *> g_pendingMarshals;
// One-shot request worker handles. HttpHvDoAsync no longer detaches: the
// shutdown sweep joins every worker (bounded by libhv request timeouts) so an
// in-flight request at exit no longer leaks its task and partially built
// result. Handles are deleted by the sweep.
static std::mutex g_workerMutex;
static std::vector<std::thread *> g_httpWorkers;
static void HttpMarshalCallback(LangModuleApi *, void *ctx) {
  auto *m = (HttpMarshalCtx *)ctx;
  {
    // Unregister before consuming: the shutdown sweep must never free a ctx
    // that the event loop callback is (or is about to be) working on.
    std::lock_guard<std::mutex> lock(g_pendingMarshalMutex);
    for (auto it = g_pendingMarshals.begin(); it != g_pendingMarshals.end(); ++it) {
      if (*it == m) {
        g_pendingMarshals.erase(it);
        break;
      }
    }
  }
  if (m->userCb != nullptr) {
    m->userCb(m->userCtx, m->result);
  }
  if (m->result != nullptr) {
    HttpHvResultFree(m->result);
  }
  delete m;
}
LangSlot HttpHvPendingMarshalSweep(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  // Join one-shot request workers first: unlike the blocking fs queue, an
  // http worker always terminates (libhv enforces request/connect timeouts),
  // so joining is bounded. In-flight workers at exit previously leaked their
  // task + partially built result; after the join every worker has posted its
  // marshal, and the sweep below frees whatever was never consumed. Handles
  // accumulate one per request and are deleted here (scripts are short-lived;
  // http.serve streaming uses a separate path).
  std::vector<std::thread *> workers;
  {
    std::lock_guard<std::mutex> lock(g_workerMutex);
    workers.swap(g_httpWorkers);
  }
  for (auto *t : workers) {
    if (t->joinable()) {
      t->join();
    }
    delete t;
  }
  std::lock_guard<std::mutex> lock(g_pendingMarshalMutex);
  for (auto *m : g_pendingMarshals) {
    if (m->result != nullptr) {
      HttpHvResultFree(m->result);
    }
    delete m;
  }
  g_pendingMarshals.clear();
  return api->MakeVoid(api);
}
// Register the namespace __finalize that sweeps unconsumed marshal ctxs at VM
// shutdown. Called once from module init.
void HttpHvRegisterShutdownSweep(LangModuleApi *api) {
  api->Set(api, api->Receiver(api), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, HttpHvPendingMarshalSweep, nullptr, 0, nullptr), LANG_SET_PUT);
}
void HttpHvResultFree(HttpHvResult *result) {
  if (result == nullptr) {
    return;
  }
  free(result->body);
  free(result->errHost);
  if (result->headerNames != nullptr) {
    for (int i = 0; i < result->numHeaders; ++i) {
      free(result->headerNames[i]);
    }
    free(result->headerNames);
  }
  if (result->headerValues != nullptr) {
    for (int i = 0; i < result->numHeaders; ++i) {
      free(result->headerValues[i]);
    }
    free(result->headerValues);
  }
  free(result);
}
struct HttpRequestTask {
  std::string method;
  std::string url;
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
  double timeoutSec{0.0};
  double connectTimeoutSec{0.0};
  bool verifyPeer{true};
  std::string caBundle;
  LangModuleApi *api;
  HttpHvCallback cb;
  void *ctx;
  // Teardown latch captured at submit time: the worker thread outlives the
  // VM and must not touch the api struct or the event loop once set.
  bool (*isShuttingDown)(LangModuleApi *) = nullptr;
};
static void HttpDoRequestSync(HttpRequestTask *task);
#ifdef _WIN32
// Fresh nonblocking-connect probe, failure path only. libhv collapses every
// Windows connect failure detected in ConnectFDTimeout into -1: its
// select()/getsockopt() success resets the thread's WSAGetLastError() to 0
// before socket_errno_negative() reads it, so refused/reset/unreachable all
// surface as ret == -1 and are indistinguishable from the return value alone.
// Re-derive the concrete error by connecting once more and reading SO_ERROR.
// Returns true only for WSAECONNREFUSED; every other outcome stays a plain
// OSError (preserving the pre-probe behavior for non-refused failures).
static bool ProbeConnectRefused(const std::string &host, int port) {
  struct addrinfo hints = {};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *ais = nullptr;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &ais) != 0 || ais == nullptr) {
    return false;
  }
  bool refused = false;
  for (struct addrinfo *ai = ais; ai != nullptr && !refused; ai = ai->ai_next) {
    SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s == INVALID_SOCKET) {
      continue;
    }
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
    if (ai->ai_family == AF_INET) {
      ((struct sockaddr_in *)(ai->ai_addr))->sin_port = htons(static_cast<u_short>(port));
    } else if (ai->ai_family == AF_INET6) {
      ((struct sockaddr_in6 *)(ai->ai_addr))->sin6_port = htons(static_cast<u_short>(port));
    }
    int cr = connect(s, ai->ai_addr, (int)ai->ai_addrlen);
    if (cr == 0) {
      refused = false;
    } else {
      int wsaErr = WSAGetLastError();
      if (wsaErr == WSAEWOULDBLOCK) {
        // Two details make or break this probe on Windows:
        // - a failed connect signals on exceptfds, not writefds (Winsock
        //   semantics; Linux readiness applies to writefds);
        // - the RST notification can be delayed by endpoint security software
        //   (observed ~1.9s on loopback), so the window must be generous.
        // A too-short or wrong-set window misreads refused as unreachable.
        fd_set writefds, exceptfds;
        FD_ZERO(&writefds);
        FD_SET(s, &writefds);
        FD_ZERO(&exceptfds);
        FD_SET(s, &exceptfds);
        struct timeval tv = {2, 500 * 1000};
        int sel = select((int)s + 1, nullptr, &writefds, &exceptfds, &tv);
        int soErr = 0;
        int soLen = (int)sizeof(soErr);
        if (sel > 0 && (FD_ISSET(s, &writefds) || FD_ISSET(s, &exceptfds)) &&
            getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soErr, &soLen) == 0) {
          wsaErr = soErr;
        } else if (sel == 0) {
          wsaErr = 0;  // unreachable within the probe window: not refused
        }
      }
      refused = (wsaErr == WSAECONNREFUSED);
    }
    closesocket(s);
  }
  freeaddrinfo(ais);
  return refused;
}
#endif
// Classify a transport failure for the module's typed exceptions
// (TimeoutError / DnsError / ConnectionRefusedError / OSError). The
// DNS pre-check runs only on the failure path (zero cost on success).
static void HttpHvClassifyFailure(int ret, const std::string &url, int *errClass, int *errcode, std::string *errHost,
                                  int *errPort) {
  HUrl hurl;
  hurl.parse(url);
  *errcode = ret;
  *errHost = hurl.host;
  *errPort = hurl.port;
  if (ret == ERR_TASK_TIMEOUT) {
    *errClass = kHttpErrTimeout;
    return;
  }
#ifdef _WIN32
  if (ret == -WSAETIMEDOUT) {
    // The connect phase failed on its own budget (libhv returns the negated
    // WSA code from its connect timeout); a connect-phase timeout is a
    // TimeoutError by the module's contract, not a generic OSError.
    *errClass = kHttpErrTimeout;
    return;
  }
#else
  if (ret == -ETIMEDOUT) {
    // The connect phase failed on its own budget (libhv returns the negated
    // errno from its connect timeout); a connect-phase timeout is a
    // TimeoutError by the module's contract, not a generic OSError.
    *errClass = kHttpErrTimeout;
    return;
  }
#endif
  if (ret == -ERR_NEW_SSL_CTX || ret == -ERR_NEW_SSL || ret == -ERR_SSL_HANDSHAKE) {
    // libhv collapses explicit SSL setup failures into its SSL error codes.
    *errClass = kHttpErrTls;
    return;
  }
  if (ret == -1 && hurl.scheme == "https") {
    // The openssl backend returns NABS(SSL_get_error(...)) for handshake
    // failures: SSL_ERROR_SSL (=1, the certificate-verification-failure
    // class) surfaces as -1. Plain-http -1 stays a socket error.
    *errClass = kHttpErrTls;
    return;
  }
  struct addrinfo hints = {};
  hints.ai_family = AF_UNSPEC;
  struct addrinfo *ais = nullptr;
  int gai = getaddrinfo(hurl.host.c_str(), nullptr, &hints, &ais);
  if (gai != 0) {
    *errClass = kHttpErrDns;
    return;
  }
  freeaddrinfo(ais);
#ifdef _WIN32
  if (ret == -WSAECONNREFUSED) {
    *errClass = kHttpErrRefused;
    return;
  }
  if (ret == -1) {
    // libhv's Windows fallback for a connect error whose concrete WSA code
    // was already lost (see ProbeConnectRefused): re-derive refused vs other.
    *errClass = ProbeConnectRefused(hurl.host, hurl.port) ? kHttpErrRefused : kHttpErrOther;
    return;
  }
  *errClass = kHttpErrOther;
#else
  *errClass = (ret == -ECONNREFUSED) ? kHttpErrRefused : kHttpErrOther;
#endif
}
// Pin the URL host's identity into the context's X509 verify parameters so
// the handshake rejects a certificate whose subject does not match the host
// the caller asked for (chain validation alone accepts any trusted cert,
// including one issued for a different host). IP-literal hosts must go
// through the param's IP field: dNSName matching never accepts an address
// literal, and matching an IP against a certificate requires an iPAddress
// subjectAltName entry.
static bool HttpHvPinHostIdentity(hssl_ctx_t ctx, const std::string &host) {
  if (ctx == nullptr || host.empty()) {
    return false;
  }
  if (strcmp(hssl_backend(), "openssl") != 0) {
    return false;
  }
  in_addr v4;
  in6_addr v6;
  bool isIp = inet_pton(AF_INET, host.c_str(), &v4) == 1 || inet_pton(AF_INET6, host.c_str(), &v6) == 1;
  X509_VERIFY_PARAM *param = SSL_CTX_get0_param((SSL_CTX *)ctx);
  if (param == nullptr) {
    return false;
  }
  return (isIp ? X509_VERIFY_PARAM_set1_ip_asc(param, host.c_str())
               : X509_VERIFY_PARAM_set1_host(param, host.c_str(), host.size())) == 1;
}
// Per-host client contexts for the default verify-on path. The module-global
// context is shared across requests to different hosts, so a pinned host
// identity cannot live there; each host gets its own context whose verify
// parameters name it. Contexts are cached per host (loading the system trust
// store per request would dominate request latency) and evicted
// least-recently-used beyond the cap.
static std::mutex g_hostCtxMutex;
static std::list<std::pair<std::string, hssl_ctx_t>> g_hostCtxs;
static const size_t kMaxHostCtxs = 8;
static hssl_ctx_t HttpHvHostContext(const std::string &host) {
  std::string key(host);
  std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  {
    std::lock_guard<std::mutex> lock(g_hostCtxMutex);
    for (auto it = g_hostCtxs.begin(); it != g_hostCtxs.end(); ++it) {
      if (it->first == key) {
        g_hostCtxs.splice(g_hostCtxs.begin(), g_hostCtxs, it);
        return it->second;
      }
    }
  }
  hssl_ctx_opt_t opt;
  memset(&opt, 0, sizeof(opt));
  opt.endpoint = HSSL_CLIENT;
  opt.verify_peer = 1;
  hssl_ctx_t ctx = hssl_ctx_new(&opt);
  if (ctx == nullptr || !HttpHvPinHostIdentity(ctx, host)) {
    // No context whose handshake could enforce the host identity: return
    // null and let the worker fail the request closed (no chain-only
    // fallback that would silently accept a foreign-host certificate).
    if (ctx != nullptr) {
      hssl_ctx_free(ctx);
    }
    hloge("[HttpHv] per-host TLS context setup failed (host=%s)", host.c_str());
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(g_hostCtxMutex);
  g_hostCtxs.emplace_front(key, ctx);
  while (g_hostCtxs.size() > kMaxHostCtxs) {
    hssl_ctx_free(g_hostCtxs.back().second);
    g_hostCtxs.pop_back();
  }
  return ctx;
}
// A dedicated per-request TLS context could not be created with the requested
// verification (caBundle failed to load, context allocation failed, host
// identity could not be pinned). Deliver a TLS-classified failure without
// connecting: sending the request after dropping the caller's private-CA
// pinning or the host-identity check would defeat the protections the call
// asked for.
static HttpHvResult *HttpHvTlsSetupFailureResult(const std::string &host, int port) {
  auto *result = (HttpHvResult *)calloc(1, sizeof(HttpHvResult));
  if (result == nullptr) {
    return nullptr;
  }
  result->errcode = -ERR_NEW_SSL_CTX;
  result->errClass = kHttpErrTls;
  result->errHost = strdup(host.c_str());
  result->errPort = port;
  return result;
}
const char *HttpHvCanonicalMethod(const char *method) {
  if (method == nullptr || method[0] == '\0') {
    return nullptr;
  }
  enum http_method m = http_method_enum(method);
  if (m == HTTP_CUSTOM_METHOD) {
    // Method names are uppercase tokens; accept lowercase input and send the
    // canonical spelling.
    std::string upper(method);
    for (auto &c : upper) {
      c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    }
    m = http_method_enum(upper.c_str());
    if (m == HTTP_CUSTOM_METHOD) {
      return nullptr;
    }
  }
  return http_method_str(m);
}
// Marshal a completed transport result back to the coroutine. When the VM
// already began destruction the pending marshal stays in the registry for the
// shutdown sweep to free, and nothing is posted into the freed event loop.
static void HttpDeliverResult(HttpRequestTask *task, HttpHvResult *result) {
  auto *marshal = new HttpMarshalCtx{task->api, task->cb, task->ctx, result};
  {
    std::lock_guard<std::mutex> lock(g_pendingMarshalMutex);
    g_pendingMarshals.push_back(marshal);
  }
  if (task->isShuttingDown == nullptr || !task->isShuttingDown(task->api)) {
    hlogd("[HttpHv] worker: posting result to event loop");
    task->api->loop->Post(task->api, HttpMarshalCallback, marshal);
  }
}
static void HttpDoRequestSyncThunk(void *ctx) { HttpDoRequestSync(static_cast<HttpRequestTask *>(ctx)); }
static void HttpDoRequestSync(HttpRequestTask *task) {
  hlogd("[HttpHv] worker: %s %s timeout=%dms connectTimeout=%dms", task->method.c_str(), task->url.c_str(),
        (int)(task->timeoutSec * 1000), (int)(task->connectTimeoutSec * 1000));
  // The method must resolve to a spelling the request line can carry. The
  // module validates the name before dispatch; an unknown name here is a hard
  // failure instead of a silently rewritten GET.
  const char *canonicalMethod = HttpHvCanonicalMethod(task->method.c_str());
  if (canonicalMethod == nullptr) {
    hloge("[HttpHv] worker: unsupported method '%s'", task->method.c_str());
    auto *result = (HttpHvResult *)calloc(1, sizeof(HttpHvResult));
    result->errcode = -1;
    result->errClass = kHttpErrOther;
    HttpDeliverResult(task, result);
    delete task;
    return;
  }
  auto *cli = http_client_new();
  // TLS: a verify-on https request enforces both the certificate chain and
  // the server's identity for the host the URL names. verify=false / caBundle
  // requests use a dedicated per-request context (freed after the send); a
  // default request uses a cached per-host context whose X509 verify
  // parameters pin the URL host. Setup failure fails the request closed
  // before any connection is made.
  HUrl hurl;
  hurl.parse(task->url);
  bool isHttps = hurl.scheme == "https";
  hssl_ctx_t taskCtx = nullptr;
  bool taskCtxOwned = false;
  bool tlsSetupFailed = false;
  if (isHttps) {
    hssl_ctx_opt_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.endpoint = HSSL_CLIENT;
    opt.verify_peer = task->verifyPeer ? 1 : 0;
    opt.ca_file = task->caBundle.c_str();
    if (task->verifyPeer) {
      if (!task->caBundle.empty()) {
        taskCtx = hssl_ctx_new(&opt);
        if (taskCtx == nullptr) {
          hloge("[HttpHv] worker: hssl_ctx_new failed (caBundle=%s)", task->caBundle.c_str());
        } else if (!HttpHvPinHostIdentity(taskCtx, hurl.host)) {
          hssl_ctx_free(taskCtx);
          taskCtx = nullptr;
        } else {
          taskCtxOwned = true;
        }
      } else {
        taskCtx = HttpHvHostContext(hurl.host);
      }
      if (taskCtx == nullptr) {
        tlsSetupFailed = true;
      } else {
        http_client_set_ssl_ctx(cli, taskCtx);
      }
    } else {
      taskCtx = hssl_ctx_new(&opt);
      if (taskCtx != nullptr) {
        taskCtxOwned = true;
        http_client_set_ssl_ctx(cli, taskCtx);
      } else {
        hloge("[HttpHv] worker: unverified TLS context allocation failed");
      }
    }
  }
  if (tlsSetupFailed) {
    hloge("[HttpHv] worker: TLS setup failed, request not sent (url=%s)", task->url.c_str());
    auto *result = HttpHvTlsSetupFailureResult(hurl.host, hurl.port);
    if (result != nullptr) {
      HttpDeliverResult(task, result);
    }
    http_client_del(cli);
    delete task;
    return;
  }
  auto req = std::make_shared<HttpRequest>();
  req->method = http_method_enum(canonicalMethod);
  req->url = task->url;
  // Disable the stock fail retry: HttpRequest::Init presets retry_count=1,
  // which resends the whole request once after a send/recv failure - a
  // non-idempotent POST whose first attempt the server already acted on
  // would be submitted twice. Retrying is the caller's decision.
  req->retry_count = 0;
  req->retry_delay = 0;
  // libhv stores timeout/connect_timeout as uint16_t SECONDS; 0 means "not
  // set" and falls back to libhv defaults (10s connect). Round fractional
  // seconds UP so e.g. connectTimeout=0.001 becomes 1s instead of truncating
  // to 0 and silently blocking for the 10s default on unroutable hosts. The
  // adapter validates the value range.
  req->timeout = static_cast<uint16_t>(std::ceil(task->timeoutSec));
  req->connect_timeout = static_cast<uint16_t>(std::ceil(task->connectTimeoutSec));
  if (!task->body.empty()) {
    req->body = task->body;
  }
  for (auto &h : task->headers) {
    req->headers[h.first] = h.second;
  }
  auto resp = std::make_shared<HttpResponse>();
  int ret = http_client_send(cli, req.get(), resp.get());
  if (ret != 0) {
    hloge("[HttpHv] worker: send failed ret=%d url=%s", ret, task->url.c_str());
  } else {
    hlogd("[HttpHv] worker: status=%d bodyLen=%d headers=%d url=%s", resp->status_code, (int)resp->Body().size(),
          (int)resp->headers.size(), task->url.c_str());
  }
  auto *result = (HttpHvResult *)calloc(1, sizeof(HttpHvResult));
  result->errcode = 0;
  result->errClass = kHttpErrNone;
  result->errHost = nullptr;
  result->errPort = 0;
  if (ret != 0) {
    // Request failed before any HTTP response: classify the failure so the
    // adapter can throw the module's typed exception.
    std::string errHost;
    int errPort = 0;
    HttpHvClassifyFailure(ret, task->url, &result->errClass, &result->errcode, &errHost, &errPort);
    result->errHost = strdup(errHost.c_str());
    result->errPort = errPort;
    // Leave the body null so the adapter knows no HTTP response arrived.
  } else if (resp != nullptr) {
    result->status = resp->status_code;
    const std::string &bodyStr = resp->Body();
    result->bodyLen = (int)bodyStr.size();
    result->body = (char *)malloc(result->bodyLen + 1);
    if (result->body != nullptr) {
      memcpy(result->body, bodyStr.c_str(), result->bodyLen);
      result->body[result->bodyLen] = '\0';
    }
    // Capture response headers (deep-copy into NUL-terminated strings so the
    // caller does not need to keep the libhv response alive). Set-Cookie
    // headers never reach resp->headers: the parser moves them into the
    // parsed cookie structs, so they are reconstructed here from resp->cookies
    // (each dump() carries the attributes; a duplicate Set-Cookie name in the
    // dict form keeps the last one).
    int hcount = static_cast<int>(resp->headers.size()) + static_cast<int>(resp->cookies.size());
    result->numHeaders = hcount;
    if (hcount > 0) {
      result->headerNames = (char **)calloc(static_cast<size_t>(hcount), sizeof(char *));
      result->headerValues = (char **)calloc(static_cast<size_t>(hcount), sizeof(char *));
      int idx = 0;
      for (const auto &kv : resp->headers) {
        if (idx >= hcount) {
          break;
        }
        result->headerNames[idx] = strdup(kv.first.c_str());
        result->headerValues[idx] = strdup(kv.second.c_str());
        ++idx;
      }
      for (const auto &cookie : resp->cookies) {
        if (idx >= hcount) {
          break;
        }
        std::string ck = cookie.dump();
        result->headerNames[idx] = strdup("Set-Cookie");
        result->headerValues[idx] = strdup(ck.c_str());
        ++idx;
      }
      result->numHeaders = idx;
    }
  }
  HttpDeliverResult(task, result);
  http_client_del(cli);
  if (taskCtx != nullptr && taskCtxOwned) {
    hssl_ctx_free(taskCtx);
  }
  delete task;
}
void HttpHvDoAsync(const char *method, const char *url, const char *body, int bodyLen, HttpHvHeader *headers,
                   int numHeaders, double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                   LangModuleApi *api, HttpHvCallback cb, void *ctx) {
  if (url == nullptr) {
    hlogw("[HttpHv] async request: null url, invoking callback with null result");
    cb(ctx, nullptr);
    return;
  }
  hlogi("[HttpHv] >>> %s %s bodySize=%d headers=%d", method, url, bodyLen, numHeaders);
  // Under a host-driven virtual clock the caller's overall timer decides the
  // timeout on virtual time; the transport's real-time budgets are lifted so
  // elapsed real time cannot end the request first.
  {
    const LangPolicyApi *policy = api->policy;
    if (policy != nullptr && policy->IsVirtualClock != nullptr && policy->IsVirtualClock(api) != 0) {
      timeoutSec = 65535.0;
      connectTimeoutSec = 65535.0;
    }
  }
  auto *task = new HttpRequestTask();
  task->method = method ? method : "GET";
  task->url = url;
  task->timeoutSec = timeoutSec;
  task->connectTimeoutSec = connectTimeoutSec;
  task->verifyPeer = verifyPeer;
  task->caBundle = caBundle != nullptr ? caBundle : "";
  task->api = api;
  task->cb = cb;
  task->ctx = ctx;
  task->isShuttingDown = api->vm->IsVmShuttingDown;
  if (body != nullptr && bodyLen > 0) {
    task->body = std::string(body, bodyLen);
  }
  for (int i = 0; i < numHeaders; ++i) {
    if (headers[i].name != nullptr && headers[i].value != nullptr) {
      task->headers.emplace_back(headers[i].name, headers[i].value);
    }
  }
  // Submit to the shared blocking pool (AL_BLOCKING_QUEUE_WORKERS, bounded queue
  // with inline backpressure) instead of spawning a thread per request:
  // connection storms no longer explode the thread count. The task is
  // self-freeing (HttpDoRequestSync deletes it after the callback).
  // Initialize the completion hub first: the pool's quiescent-exemption
  // probe (watchdog) arms only in event-loop mode, and this
  // submit is the only pool entry http coroutines park on.
  CoroCompletionHub::Instance().Initialize(api);
  BlockingWorkQueue::Instance().Submit(WorkItem{HttpDoRequestSyncThunk, task, nullptr});
}
void HttpHvGetAsync(const char *url, double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                    LangModuleApi *api, HttpHvCallback cb, void *ctx) {
  HttpHvDoAsync("GET", url, nullptr, 0, nullptr, 0, timeoutSec, connectTimeoutSec, verifyPeer, caBundle, api, cb, ctx);
}
void HttpHvPostAsync(const char *url, const char *body, int bodyLen, HttpHvHeader *headers, int numHeaders,
                     double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                     LangModuleApi *api, HttpHvCallback cb, void *ctx) {
  HttpHvDoAsync("POST", url, body, bodyLen, headers, numHeaders, timeoutSec, connectTimeoutSec, verifyPeer, caBundle,
                api, cb, ctx);
}
// ========== Streaming POST ==========
//
// The worker thread connects, sends the request, and receives the response
// incrementally via libhv's low-level API:
//   http_client_send_header(cli, req)   -> connect + submit request + send all bytes
//   http_client_recv_response(cli, &resp) -> loop { recv -> FeedRecvData } until complete
// The response's http_cb fires per decoded body chunk (chunked/content-length
// framing already stripped by the parser). Each chunk is pushed to a
// mutex-protected queue and the blocked coroutine is woken via a posted
// event-loop callback, so the ALang chunk callback runs on the VM thread
// between CoroBlock yields -- giving true incremental delivery.
struct HttpStreamTask {
  std::string url;
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
  double timeoutSec{0.0};
  double connectTimeoutSec{0.0};
  bool verifyPeer{true};
  std::string caBundle;
  std::shared_ptr<HttpStreamState> state;
};
// Wakeup object holds its own shared_ptr copy so the stream state survives
// until the callback fires, even if the worker thread and the caller have
// already released theirs.
struct HttpStreamWakeup {
  std::shared_ptr<HttpStreamState> state;
};
static void HttpStreamResumeCallback(LangModuleApi *, void *ctx) {
  auto *w = static_cast<HttpStreamWakeup *>(ctx);
  auto *state = w->state.get();
  bool active = false;
  {
    std::lock_guard<std::mutex> lock(state->mtx);
    active = state->active;
  }
  hlogd("[HttpHv] stream wakeup: active=%d", active);
  if (active) {
    // A rejected wakeup means the coroutine is currently parked on a
    // different wait (e.g. the cooperative-stdout lock inside the chunk
    // callback). Re-post so the chunk is not lost; the coroutine returns to
    // its stream wait once the foreign wait resolves (or active flips false
    // on completion/abort, which stops the retries).
    LangWakeOpts wakeOpts{};
    wakeOpts.structSize = sizeof(LangWakeOpts);
    wakeOpts.frame = state->langCoro;
    wakeOpts.ioContext = state->httpCtx;
    int delivered = LANG_WAKE_REJECTED;
    state->api->coro->Wake(state->api, &wakeOpts, &delivered);
    if (delivered != LANG_WAKE_DELIVERED) {
      auto *retry = new HttpStreamWakeup{w->state};
      state->api->loop->Post(state->api, HttpStreamResumeCallback, retry);
      // The posted callback owns its ctx (ProcessPostedCallbacks never
      // frees it), so the rejected wrapper must be released here: the retry
      // carries its own shared_ptr copy, and this w has no other owner.
      delete w;
      return;
    }
    state->api->loop->Stop(state->api);
  }
  delete w;
}
static void NotifyStreamWakeup(const std::shared_ptr<HttpStreamState> &state) {
  // Skip posting once the coroutine has aborted/abandoned the stream: after
  // abort the event loop may be torn down (process exit / coroutine teardown)
  // and the loop Post entry would dereference freed memory. The worker
  // keeps draining the socket into state->chunks (safe - state is kept alive
  // by the worker's shared_ptr) but no longer touches the VM/event loop.
  bool active = false;
  {
    std::lock_guard<std::mutex> lock(state->mtx);
    active = state->active;
  }
  if (!active) {
    return;
  }
  // Teardown latch: the event loop is gone or going away once the VM began
  // destruction. Drop the wakeup; the worker keeps draining into state->chunks
  // (kept alive by its shared_ptr) and exits silently.
  if (state->isShuttingDown != nullptr && state->isShuttingDown(nullptr)) {
    return;
  }
  auto *w = new HttpStreamWakeup{state};
  state->api->loop->Post(state->api, HttpStreamResumeCallback, w);
}
static void HttpDoPostStreamSync(HttpStreamTask *task) {
  hlogd("[HttpHv] stream worker: POST %s timeout=%dms connectTimeout=%dms", task->url.c_str(),
        (int)(task->timeoutSec * 1000), (int)(task->connectTimeoutSec * 1000));
  auto &state = task->state;
  auto *cli = http_client_new();
  // TLS: same contract as the synchronous path -- verify-on https requests
  // pin the URL host's identity into the context (cached per host for
  // default requests, dedicated per request for caBundle), verify=false
  // uses a dedicated unverified context, and setup failure fails the
  // stream closed before any connection.
  HUrl hurl;
  hurl.parse(task->url);
  bool isHttps = hurl.scheme == "https";
  hssl_ctx_t taskCtx = nullptr;
  bool taskCtxOwned = false;
  bool tlsSetupFailed = false;
  if (isHttps) {
    hssl_ctx_opt_t opt;
    memset(&opt, 0, sizeof(opt));
    opt.endpoint = HSSL_CLIENT;
    opt.verify_peer = task->verifyPeer ? 1 : 0;
    opt.ca_file = task->caBundle.c_str();
    if (task->verifyPeer) {
      if (!task->caBundle.empty()) {
        taskCtx = hssl_ctx_new(&opt);
        if (taskCtx == nullptr) {
          hloge("[HttpHv] stream worker: hssl_ctx_new failed (caBundle=%s)", task->caBundle.c_str());
        } else if (!HttpHvPinHostIdentity(taskCtx, hurl.host)) {
          hssl_ctx_free(taskCtx);
          taskCtx = nullptr;
        } else {
          taskCtxOwned = true;
        }
      } else {
        taskCtx = HttpHvHostContext(hurl.host);
      }
      if (taskCtx == nullptr) {
        tlsSetupFailed = true;
      } else {
        http_client_set_ssl_ctx(cli, taskCtx);
      }
    } else {
      taskCtx = hssl_ctx_new(&opt);
      if (taskCtx != nullptr) {
        taskCtxOwned = true;
        http_client_set_ssl_ctx(cli, taskCtx);
      } else {
        hloge("[HttpHv] stream worker: unverified TLS context allocation failed");
      }
    }
  }
  if (tlsSetupFailed) {
    hloge("[HttpHv] stream worker: TLS setup failed, request not sent (url=%s)", task->url.c_str());
    {
      std::lock_guard<std::mutex> lock(state->mtx);
      state->errorMsg = "TLS setup failed (caBundle could not be loaded or host identity could not be pinned)";
      state->errClass = kHttpErrTls;
      state->errcode = -ERR_NEW_SSL_CTX;
      state->errHost = hurl.host;
      state->errPort = hurl.port;
    }
    http_client_del(cli);
    delete task;
    return;
  }
  auto req = std::make_shared<HttpRequest>();
  req->method = http_method_enum("POST");
  req->url = task->url;
  // No stock fail retry and a caller-budgeted dial phase: same contract as
  // the buffered request path.
  req->retry_count = 0;
  req->retry_delay = 0;
  // http_client_exec derives so_rcvtimeo from req->timeout on each recv call,
  // so this is a per-recv idle timeout -- callers pass a generous value for
  // long-spaced streaming chunks (e.g. LLM token generation). req->connect_timeout
  // bounds the connect phase. Stock libhv API only -- no custom recv-timeout
  // setter needed. Round fractional seconds UP (uint16_t seconds; 0 = unset
  // falls back to libhv defaults).
  req->timeout = static_cast<uint16_t>(std::ceil(task->timeoutSec));
  req->connect_timeout = static_cast<uint16_t>(std::ceil(task->connectTimeoutSec));
  if (!task->body.empty()) {
    req->body = task->body;
  }
  for (auto &h : task->headers) {
    req->headers[h.first] = h.second;
  }
  // Set the chunk callback BEFORE http_client_send: send + recv happen in one
  // call (http_client_exec), and body chunks are delivered to resp.http_cb
  // synchronously inside FeedRecvData on this worker thread.
  HttpResponse resp;
  resp.http_cb = [state](HttpMessage *msg, http_parser_state st, const char *data, size_t size) {
    if (st == HP_HEADERS_COMPLETE) {
      // Capture status + headers as soon as the response head is parsed (the
      // parser filled msg->status_code / msg->headers before this callback
      // fires). http_client_exec keeps recv-ing past the head for length-less
      // SSE-style streams (no Content-Length, connection kept alive) and only
      // ends via idle timeout / EOF, so waiting for exec to return would lose
      // the head whenever the callback aborts the stream or the stream ends
      // mid-flight.
      auto *res = static_cast<HttpResponse *>(msg);
      std::lock_guard<std::mutex> lock(state->mtx);
      state->responseStatus = res->status_code;
      state->responseHeaders.clear();
      for (const auto &kv : res->headers) {
        state->responseHeaders.emplace_back(kv.first, kv.second);
      }
      // Set-Cookie headers are parsed into the cookie structs (never into
      // headers); reconstruct them so streamed responses can carry cookies.
      for (const auto &cookie : res->cookies) {
        state->responseHeaders.emplace_back("Set-Cookie", cookie.dump());
      }
      return;
    }
    if (st == HP_BODY && data != nullptr && size > 0) {
      hlogd("[HttpHv] stream worker: chunk %d bytes", (int)size);
      {
        std::lock_guard<std::mutex> lock(state->mtx);
        state->chunks.push_back(std::string(data, size));
      }
      NotifyStreamWakeup(state);
    }
  };
  // Send request + receive response in one call. http_client_exec's recv loop
  // manages so_rcvtimeo (from req->timeout) and clean-EOF (IsEof) via the
  // stock libhv code path -- no need for the low-level split API
  // (send_header + recv_response) or a custom recv-timeout setter.
  int ret = http_client_send(cli, req.get(), &resp);
  if (ret != 0) {
    bool aborted = false;
    bool gotHead = false;
    {
      std::lock_guard<std::mutex> lock(state->mtx);
      aborted = state->abort;
      gotHead = state->responseStatus != 0;
    }
    if (aborted || gotHead) {
      // The response head was received (or the callback already aborted), so
      // the nonzero return is the stream ending mid-flight, not a request
      // failure: length-less SSE-style streams never reach message-complete
      // while the server keeps the connection open, and exec only returns on
      // the recv idle timeout, EOF, or a reset. The bytes received so far
      // stay in fullBody and the (partial) Response is built from them.
      hlogw("[HttpHv] stream worker: stream ended on recv ret=%d (%s) status=%d", ret, http_client_strerror(ret),
            resp.status_code);
    } else {
      hloge("[HttpHv] streaming send/recv failed: %d %s", ret, http_client_strerror(ret));
      std::string errHost;
      int errPort = 0;
      int errClass = kHttpErrNone;
      int errcode = 0;
      HttpHvClassifyFailure(ret, task->url, &errClass, &errcode, &errHost, &errPort);
      std::lock_guard<std::mutex> lock(state->mtx);
      state->errorMsg = std::string("send/recv failed: ") + http_client_strerror(ret);
      state->errClass = errClass;
      state->errcode = errcode;
      state->errHost = errHost;
      state->errPort = errPort;
    }
  }
  {
    std::lock_guard<std::mutex> lock(state->mtx);
    state->streamDone = true;
  }
  hlogd("[HttpHv] stream worker: complete");
  NotifyStreamWakeup(state);
  http_client_del(cli);
  if (taskCtx != nullptr && taskCtxOwned) {
    hssl_ctx_free(taskCtx);
  }
  delete task;
}
void HttpHvPostStreamAsync(const char *url, const char *body, int bodyLen, HttpHvHeader *headers, int numHeaders,
                           double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                           const std::shared_ptr<HttpStreamState> &state) {
  hlogi("[HttpHv] >>> streaming POST %s bodySize=%d headers=%d", url, bodyLen, numHeaders);
  {
    const LangPolicyApi *policy = state->api->policy;
    if (policy != nullptr && policy->IsVirtualClock != nullptr && policy->IsVirtualClock(state->api) != 0) {
      timeoutSec = 65535.0;
      connectTimeoutSec = 65535.0;
    }
  }
  auto *task = new HttpStreamTask();
  task->url = url ? url : "";
  task->timeoutSec = timeoutSec;
  task->connectTimeoutSec = connectTimeoutSec;
  task->verifyPeer = verifyPeer;
  task->caBundle = caBundle != nullptr ? caBundle : "";
  task->state = state;
  if (body != nullptr && bodyLen > 0) {
    task->body = std::string(body, bodyLen);
  }
  for (int i = 0; i < numHeaders; ++i) {
    if (headers[i].name != nullptr && headers[i].value != nullptr) {
      task->headers.emplace_back(headers[i].name, headers[i].value);
    }
  }
  std::thread thr(
    [](HttpStreamTask *t) {
      // Detached service thread: an escaping exception would terminate the
      // process with no diagnostic - report and stop hard instead.
      try {
        HttpDoPostStreamSync(t);
      } catch (const std::exception &e) {
        fprintf(stderr, "[FATAL] http request worker exception: %s\n", e.what());
        std::_Exit(EXIT_FAILURE);
      } catch (...) {
        fprintf(stderr, "[FATAL] http request worker unknown exception\n");
        std::_Exit(EXIT_FAILURE);
      }
    },
    task);
  thr.detach();
}
// ========== Queue-mode server ==========
// Type tag for HttpHvClose dispatch (the autonomous wrapper server family was
// removed together with the data serve modes; only the queue server remains).
enum { kServerTypeQueue = 1 };
struct HttpServerBase {
  int type_;
};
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
  // SSE streaming via HttpResponseWriter (set by ctx_handler)
  bool isStream{false};
  HttpResponseWriterPtr writer;  // Owns the SSE writer for incremental writes
  bool streamDone{false};
  // Per-request stream lifecycle. started: HttpHvStreamStart ran. writeClosed:
  // end()/respond happened - writes are rejected afterwards. A pre-start end
  // sets pendingEnd instead and the start replays the buffered operations in
  // order (writes, then the close), so a writer coroutine may run before the
  // handler's {stream:true} return is applied.
  bool streamStarted{false};
  bool writeClosed{false};
  bool pendingEnd{false};
  std::deque<std::string> pendingWrites;
};
struct HttpQueueServer : HttpServerBase {
  HttpQueueServer() { type_ = kServerTypeQueue; }
  // Graceful stop: accepting=false rejects NEW requests (503) while already
  // accepted ones keep draining; the loop and listener close later in
  // HttpHvClose once the drain completed.
  std::atomic<bool> accepting{true};
  hv::HttpServer *server;
  HttpService *service;
  std::mutex mtx;
  std::condition_variable cv;
  std::queue<HttpQueueRequestPtr> pendingRequests;
  std::atomic<bool> running{true};
  // Number of threads currently blocked in HttpHvDequeueRequestBlocking.
  // HttpHvClose waits for this to reach 0 after notify before freeing the
  // server, so a waking waiter never re-locks a deleted mutex.
  std::atomic<int> blockingWaiters{0};
  int nextId{1};
  void (*wakeupCb)(void *ctx){nullptr};
  void *wakeupCtx{nullptr};
};
// Backpressure bounds for the queue server. Concurrent requests beyond the
// pending cap get 503 (the server is overloaded, not broken); a declared
// request body beyond the size cap gets 413 before the handler runs. A
// chunked body that never declares its size is accumulated by the parser
// before the handler sees it - that residual unbounded shape is a transport
// limitation, recorded in the module ticket.
static const size_t kHttpPendingRequestCap = 256;
static const size_t kHttpRequestBodyCap = 64 * 1024 * 1024;
void *HttpHvServeQueue(const char *host, int port, void (*wakeupCb)(void *ctx), void *wakeupCtx, const char *certFile,
                       const char *keyFile) {
  hlogd("[HttpHv] serveQueue %s:%d tls=%d", host, port, certFile != nullptr);
  auto *qs = new HttpQueueServer();
  qs->wakeupCb = wakeupCb;
  qs->wakeupCtx = wakeupCtx;
  qs->service = new HttpService();
  // Use http_ctx_handler to get access to HttpResponseWriterPtr for SSE streaming.
  // For non-streaming requests: block until response is ready, then End().
  // For streaming requests: store writer in req, return HTTP_STATUS_NEXT (0) so
  // the handler is NOT finalized -- subsequent SSEvent() calls write directly to socket.
  auto ctxHandlerFactory = [qs](const HttpContextPtr &ctx) -> int {
    if (!qs->running || !qs->accepting) {
      hlogw("[HttpHv] request rejected: server stopping or shut down");
      return 503;
    }
    {
      std::lock_guard<std::mutex> lock(qs->mtx);
      if (qs->pendingRequests.size() >= kHttpPendingRequestCap) {
        hlogw("[HttpHv] request rejected: pending queue full (%d)", (int)qs->pendingRequests.size());
        return 503;
      }
    }
    {
      std::string cl = ctx->request->GetHeader("Content-Length");
      if (!cl.empty()) {
        long long declared = atoll(cl.c_str());
        if (declared > (long long)kHttpRequestBodyCap) {
          hlogw("[HttpHv] request rejected: declared body %lld over the cap", declared);
          return 413;
        }
      }
    }
    HttpRequest *hvReq = ctx->request.get();
    HttpResponseWriterPtr writer = ctx->writer;
    auto req = std::make_shared<HttpQueueRequest>();
    {
      std::lock_guard<std::mutex> lock(qs->mtx);
      req->id = qs->nextId++;
    }
    req->method = http_method_str(hvReq->method);
    req->path = hvReq->path;
    req->body = hvReq->body;
    req->writer = writer;  // Store writer for SSE streaming access
    for (auto &[name, value] : hvReq->headers) {
      req->headers.emplace_back(name, value);
    }
    // libhv's HTTP/1 parser moves Cookie headers out of the header map into
    // the parsed cookie structs, so a plain header copy loses every request
    // cookie. Rebuild one Cookie header entry from the parsed cookies (name
    // plus its key/value pairs, joined the way the header was sent).
    if (!hvReq->cookies.empty()) {
      std::string cookieHeader;
      for (const auto &cookie : hvReq->cookies) {
        if (!cookieHeader.empty()) {
          cookieHeader += "; ";
        }
        cookieHeader += cookie.dump();
      }
      req->headers.emplace_back("Cookie", cookieHeader);
    }
    {
      std::lock_guard<std::mutex> lock(qs->mtx);
      qs->pendingRequests.push(req);
    }
    hlogd("[HttpHv] request queued: id=%d %s %s", req->id, req->method.c_str(), req->path.c_str());
    if (qs->wakeupCb != nullptr) {
      qs->wakeupCb(qs->wakeupCtx);
    }
    // Wake a main-context blocking dequeue (HttpHvDequeueRequestBlocking).
    qs->cv.notify_all();
    // Complete asynchronously for BOTH shapes (plain and SSE): return
    // HTTP_STATUS_NEXT so this thread - the only hv loop worker
    // (setThreadNum(1)) - returns to its loop immediately. The old code
    // blocked here until the ALang handler set responseReady, which
    // serialized every later request behind the slowest in-flight handler:
    // the next connection's accept/queue/wakeup sat in the kernel backlog
    // until the previous handler finished. The response is written by
    // HttpHvRespondRequest (plain) / the stream ends via HttpHvStreamEnd
    // (SSE) on the handler-completion path; the request lives as long as
    // its shared references (queue, handler, stream objects).
    return HTTP_STATUS_NEXT;
  };
  // Register catch-all routes. libhv wildcard "/*" matches multi-segment paths
  // like /events/live but NOT the root path "/" (wildcard requires at least one
  // char after the prefix). So we register both "/" and "/*" to cover all paths.
  // Actual path dispatching is done by the ALang handler callback, not libhv routing.
  qs->service->GET("/", ctxHandlerFactory);
  qs->service->GET("/*", ctxHandlerFactory);
  qs->service->POST("/", ctxHandlerFactory);
  qs->service->POST("/*", ctxHandlerFactory);
  qs->service->PUT("/", ctxHandlerFactory);
  qs->service->PUT("/*", ctxHandlerFactory);
  qs->service->Delete("/", ctxHandlerFactory);
  qs->service->Delete("/*", ctxHandlerFactory);
  qs->service->PATCH("/", ctxHandlerFactory);
  qs->service->PATCH("/*", ctxHandlerFactory);
  qs->service->HEAD("/", ctxHandlerFactory);
  qs->service->HEAD("/*", ctxHandlerFactory);
  qs->service->Handle("OPTIONS", "/", ctxHandlerFactory);
  qs->service->Handle("OPTIONS", "/*", ctxHandlerFactory);
  qs->server = new hv::HttpServer(qs->service);
  qs->server->setHost(host);
  if (certFile != nullptr && keyFile != nullptr) {
    // TLS listener: the requested port serves https only.
    // newSslCtx hands ownership to the server (freed on stop).
    hssl_ctx_opt_t sslOpt;
    memset(&sslOpt, 0, sizeof(sslOpt));
    sslOpt.endpoint = HSSL_SERVER;
    sslOpt.crt_file = certFile;
    sslOpt.key_file = keyFile;
    if (qs->server->newSslCtx(&sslOpt) != 0) {
      hloge("[HttpHv] serveQueue: newSslCtx failed (cert=%s key=%s)", certFile, keyFile);
      delete qs->server;
      delete qs->service;
      delete qs;
      return nullptr;
    }
    qs->server->setPort(-1, port);
  } else {
    qs->server->setPort(port);
  }
  qs->server->setThreadNum(1);
  int ret = qs->server->start();
  if (ret != 0) {
    hloge("[HttpHv] serveQueue start failed %s:%d ret=%d", host, port, ret);
    delete qs->server;
    delete qs->service;
    delete qs;
    return nullptr;
  }
  hlogi("[HttpHv] serveQueue started %s:%d", host, port);
  return (void *)qs;
}
HttpQueueRequestPtr HttpHvDequeueRequest(void *server) {
  if (server == nullptr) {
    return nullptr;
  }
  auto *qs = static_cast<HttpQueueServer *>(server);
  std::lock_guard<std::mutex> lock(qs->mtx);
  if (qs->pendingRequests.empty()) {
    hlogd("[HttpHv] dequeue: empty");
    return nullptr;
  }
  HttpQueueRequestPtr req = qs->pendingRequests.front();
  qs->pendingRequests.pop();
  hlogd("[HttpHv] dequeue: id=%d %s %s", req->id, req->method.c_str(), req->path.c_str());
  return req;
}
// Blocking dequeue used by main-context handler-mode serve. Waits on qs->cv
// until a request is queued or the server is stopped (returns NULL when
// stopped). Each enqueue signals qs->cv; HttpHvClose sets running=false and
// notifies before freeing the server (after blockingWaiters drains).
HttpQueueRequestPtr HttpHvDequeueRequestBlocking(void *server) {
  if (server == nullptr) {
    return nullptr;
  }
  auto *qs = static_cast<HttpQueueServer *>(server);
  std::unique_lock<std::mutex> lock(qs->mtx);
  ++qs->blockingWaiters;
  while (qs->pendingRequests.empty() && qs->running) {
    qs->cv.wait(lock);
  }
  HttpQueueRequestPtr req = nullptr;
  if (!qs->pendingRequests.empty()) {
    req = qs->pendingRequests.front();
    qs->pendingRequests.pop();
  }
  --qs->blockingWaiters;
  lock.unlock();
  if (req == nullptr) {
    return nullptr;  // stopped
  }
  hlogd("[HttpHv] dequeue-blocking: id=%d %s %s", req->id, req->method.c_str(), req->path.c_str());
  return req;
}
const char *HttpHvRequestMethod(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return "";
  }
  return req->method.c_str();
}
const char *HttpHvRequestPath(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return "";
  }
  return req->path.c_str();
}
const char *HttpHvRequestBody(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return "";
  }
  return req->body.c_str();
}
int HttpHvRequestBodyLen(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return 0;
  }
  return static_cast<int>(req->body.size());
}
int HttpHvRequestNumHeaders(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return 0;
  }
  return (int)req->headers.size();
}
void HttpHvRequestReleasePayload(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return;
  }
  req->body.clear();
  req->body.shrink_to_fit();
}
const char *HttpHvRequestHeaderName(const HttpQueueRequestPtr &req, int i) {
  if (req == nullptr) {
    return nullptr;
  }
  if (i < 0 || (size_t)i >= req->headers.size()) {
    return nullptr;
  }
  return req->headers[(size_t)i].first.c_str();
}
const char *HttpHvRequestHeaderValue(const HttpQueueRequestPtr &req, int i) {
  if (req == nullptr) {
    return nullptr;
  }
  if (i < 0 || (size_t)i >= req->headers.size()) {
    return nullptr;
  }
  return req->headers[(size_t)i].second.c_str();
}
void HttpHvRespondRequest(const HttpQueueRequestPtr &req, int statusCode, const char *body, int bodyLen,
                          const char *contentType) {
  hlogd("[HttpHv] respond: id=%d status=%d bodyLen=%d", req->id, statusCode, bodyLen);
  {
    std::lock_guard<std::mutex> lock(req->mtx);
    req->statusCode = statusCode;
    if (body != nullptr && bodyLen > 0) {
      req->responseBody.assign(body, static_cast<size_t>(bodyLen));
    } else {
      req->responseBody.clear();
    }
    if (contentType != nullptr) {
      req->contentType = contentType;
    }
    req->responseReady = true;
    // A plain response closes the request for stream writes; pre-start
    // buffered writes are dropped with the never-activated stream.
    req->writeClosed = true;
  }
  req->cv.notify_one();
  // Async completion: the ctx handler returned HTTP_STATUS_NEXT at queue
  // time, so the response is written here from the handler-completion
  // context instead of blocking the single hv loop worker. HEAD requests
  // carry headers only - a body-less response with a non-zero
  // Content-Length makes the client parser wait for bytes that never
  // arrive, so the body is dropped and Content-Length reset to 0.
  if (req->writer != nullptr) {
    req->writer->response->status_code = (http_status)req->statusCode;
    if (req->method == "HEAD") {
      // A HEAD response carries the same header set GET would return -
      // including the Content-Length of the would-be body - while the body
      // itself is never sent (RFC 9110 semantics; libhv's parser skips the
      // body of HEAD responses). Zeroing the length here would make every
      // HEAD response claim an empty resource.
      req->writer->response->headers["Content-Length"] = hv::to_string((long long)req->responseBody.size());
      req->writer->response->body = "";
    } else {
      req->writer->response->body = req->responseBody;
    }
    if (!req->contentType.empty()) {
      req->writer->response->SetContentType(req->contentType.c_str());
    }
    req->writer->End();
  }
  // The request is closed for writes; it is released when the last shared
  // reference (queue, handler, stream object) drops.
}
void HttpHvStreamStart(const HttpQueueRequestPtr &req, int statusCode, const char *contentType) {
  hlogd("[HttpHv] streamStart: id=%d status=%d contentType=%s", req->id, statusCode, contentType ? contentType : "");
  {
    std::lock_guard<std::mutex> lock(req->mtx);
    req->statusCode = statusCode;
    if (contentType != nullptr) {
      req->contentType = contentType;
    }
    req->isStream = true;
    req->responseReady = true;
    req->streamStarted = true;
    // Replay the pre-start operations in order under the same lock the
    // write/end paths use (SSEvent writes to the socket): buffered writes
    // first, then a buffered end. Headers are sent with the first SSEvent.
    while (!req->pendingWrites.empty()) {
      if (req->writer != nullptr) {
        req->writer->SSEvent(req->pendingWrites.front());
      }
      req->pendingWrites.pop_front();
    }
    if (req->pendingEnd) {
      req->pendingEnd = false;
      if (req->writer != nullptr) {
        hlogi("[HttpHv] streamEnd (buffered): closing connection");
        req->writer->close(true);  // Force close the connection (not keepalive)
      }
    }
  }
  req->cv.notify_one();
  // The ctx_handler will see isStream=true and return HTTP_STATUS_NEXT,
  // keeping the writer active.
}
bool HttpHvStreamWrite(const HttpQueueRequestPtr &req, const char *data, int dataLen) {
  if (req == nullptr || data == nullptr) {
    return false;
  }
  int len = dataLen > 0 ? dataLen : (int)strlen(data);
  hlogd("[HttpHv] streamWrite: %d bytes", len);
  std::string payload(data, len);
  std::lock_guard<std::mutex> lock(req->mtx);
  if (req->writeClosed) {
    return false;  // the caller maps this to the typed stream error
  }
  // Use HttpResponseWriter::SSEvent() for real-time SSE delivery: each call
  // writes data directly to the socket -- no buffering. A write issued
  // before the start is buffered in request order and flushed by
  // HttpHvStreamStart: a writer coroutine may run before the handler's
  // {stream:true} return value is applied.
  if (!req->streamStarted) {
    req->pendingWrites.push_back(std::move(payload));
    return true;
  }
  if (req->writer != nullptr) {
    req->writer->SSEvent(payload);
  }
  return true;
}
void HttpHvStreamEnd(const HttpQueueRequestPtr &req) {
  if (req == nullptr) {
    return;
  }
  bool closeNow = false;
  {
    std::lock_guard<std::mutex> lock(req->mtx);
    if (req->writeClosed) {
      return;  // idempotent: responded or already ended
    }
    req->writeClosed = true;
    if (!req->streamStarted) {
      // Pre-start end: the start replays the buffered writes and applies
      // this close afterwards.
      req->pendingEnd = true;
      return;
    }
    closeNow = true;
  }
  // Finalize the SSE stream: close the writer connection.
  // SSE responses must close the connection to signal end of stream to the client.
  hlogi("[HttpHv] streamEnd: closing connection");
  if (closeNow && req->writer != nullptr) {
    req->writer->close(true);  // Force close the connection (not keepalive)
  }
  // The request object is released when the last shared reference drops.
}
void HttpHvClose(void *server) {
  if (server == nullptr) {
    return;
  }
  int type = *static_cast<int *>(server);
  if (type == kServerTypeQueue) {
    hlogd("[HttpHv] close queue server %p", server);
    auto *q = static_cast<HttpQueueServer *>(server);
    q->running = false;
    {
      std::lock_guard<std::mutex> lock(q->mtx);
      // Discard pending requests: their shared references drop here, so a
      // request still referenced by an in-flight handler or a stream handle
      // stays alive (and is released with its last reference).
      hlogd("[HttpHv] close queue server: discarding %d pending requests", (int)q->pendingRequests.size());
      std::queue<HttpQueueRequestPtr> empty;
      std::swap(q->pendingRequests, empty);
    }
    q->cv.notify_all();
    // Let blocked-dequeue waiters observe running=false and leave the wait
    // before the server object is freed (they re-lock q->mtx while waking).
    while (q->blockingWaiters.load() > 0) {
      std::this_thread::yield();
    }
    q->server->stop();
    delete q->server;
    delete q->service;
    delete q;
  }
}
void HttpHvStopAccept(void *server) {
  if (server == nullptr) {
    return;
  }
  auto *q = static_cast<HttpQueueServer *>(server);
  q->accepting = false;
}
int HttpHvPendingCount(void *server) {
  if (server == nullptr) {
    return 0;
  }
  auto *q = static_cast<HttpQueueServer *>(server);
  std::lock_guard<std::mutex> lock(q->mtx);
  return static_cast<int>(q->pendingRequests.size());
}
