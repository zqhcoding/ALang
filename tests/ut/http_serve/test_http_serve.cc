// Unit tests for HttpHvDequeueRequestBlocking (dual-mode full-blocking serve).
//
// Covers the primitive behind main-context handler-mode http.serve:
//   1. Blocking dequeue wakes when a real HTTP request arrives and the
//      responded request reaches the client (enqueue -> cv notify path).
//   2. A second blocked waiter is woken with nullptr when the server is
//      closed (running=false + notify + drain-before-free path).
//   3. The non-blocking dequeue stays poll-semantics (nullptr when empty).
//
// Written in C++ (not ALang) because it drives raw cv/thread timing and the
// native queue API directly -- unrepresentable in ALang tests.
//
// Assert style, aligned with tests/ut/event_loop.

#include "http_hv.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

#include <hv/HttpClient.h>
#include <hv/hlog.h>

namespace {

// Finds a free port by trying to start the queue server on consecutive ports.
void *StartQueueServerOnFreePort(const char *host, int basePort, int attempts, int &portOut) {
  for (int i = 0; i < attempts; ++i) {
    int port = basePort + i;
    void *srv = HttpHvServeQueue(host, port, nullptr, nullptr, nullptr, nullptr);
    if (srv != nullptr) {
      portOut = port;
      return srv;
    }
  }
  return nullptr;
}

// Sends one synchronous GET via the libhv client. Returns the response or
// nullptr when the request failed entirely.
std::shared_ptr<HttpResponse> SendGet(const std::string &url, int timeoutSec) {
  http_client_t *cli = http_client_new(nullptr, 0, 0);
  assert(cli != nullptr);
  auto req = std::make_shared<HttpRequest>();
  req->method = HTTP_GET;
  req->url = url;
  req->timeout = (uint16_t)timeoutSec;
  req->connect_timeout = (uint16_t)timeoutSec;
  auto resp = std::make_shared<HttpResponse>();
  int ret = http_client_send(cli, req.get(), resp.get());
  http_client_del(cli);
  if (ret != 0) {
    return nullptr;
  }
  return resp;
}

void TestBlockingDequeueServesRealRequest() {
  int port = 0;
  void *srv = StartQueueServerOnFreePort("127.0.0.1", 19670, 16, port);
  if (srv == nullptr) {
    // All candidate ports busy: nothing to assert about the environment.
    std::printf("skipped (no free port)\n");
    return;
  }

  // Non-blocking dequeue on a fresh empty server must not block.
  assert(HttpHvDequeueRequest(srv) == nullptr);

  // Blocked waiter thread: dequeue -> respond 200 "ut-ok".
  std::thread waiter([srv]() {
    HttpQueueRequestPtr req = HttpHvDequeueRequestBlocking(srv);
    assert(req != nullptr);
    assert(std::string(HttpHvRequestMethod(req)) == "GET");
    assert(std::string(HttpHvRequestPath(req)) == "/ut");
    HttpHvRespondRequest(req, 200, "ut-ok", 5, "text/plain");
  });

  // Give the waiter time to actually enter cv.wait.
  std::this_thread::sleep_for(std::chrono::milliseconds(100));

  auto resp = SendGet("http://127.0.0.1:" + std::to_string(port) + "/ut", 3);
  assert(resp != nullptr);
  assert(resp->status_code == 200);
  assert(resp->Body() == "ut-ok");

  waiter.join();
  HttpHvClose(srv);
  std::printf("blocking dequeue serves real request: OK\n");
}

void TestCloseWakesBlockedDequeueWithNull() {
  int port = 0;
  void *srv = StartQueueServerOnFreePort("127.0.0.1", 19700, 16, port);
  if (srv == nullptr) {
    std::printf("skipped (no free port)\n");
    return;
  }

  std::thread waiter([srv]() {
    // Must return nullptr (not hang, not crash) once the server closes.
    HttpQueueRequestPtr req = HttpHvDequeueRequestBlocking(srv);
    assert(req == nullptr);
  });

  // Let the waiter enter cv.wait, then close from the main thread.
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  HttpHvClose(srv);
  waiter.join();
  std::printf("close wakes blocked dequeue with null: OK\n");
}

}  // namespace

int main() {
  // Silence libhv's own file logging in the UT process.
  hlog_set_level(LOG_LEVEL_ERROR);

  TestBlockingDequeueServesRealRequest();
  TestCloseWakesBlockedDequeueWithNull();
  std::printf("all http_serve UTs passed\n");
  return 0;
}
