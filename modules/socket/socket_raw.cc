#include "socket_raw.h"

#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cerrno>
#include <thread>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>

static int SocketCreateNonBlocking(void) {
#ifdef __linux__
  int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) return -1;
  return fd;
#else
  auto SetNonblockCloexec = [](int fd) -> int {
    if (fd < 0) return -1;
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -1;
#ifdef __APPLE__
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#else
    flags = fcntl(fd, F_GETFD);
    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) return -1;
#endif
    return 0;
  };
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  if (SetNonblockCloexec(fd) < 0) { close(fd); return -1; }
  return fd;
#endif
}

static int UdpCreateNonBlocking(void) {
#ifdef __linux__
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) return -1;
  return fd;
#else
  auto SetNonblockCloexec = [](int fd) -> int {
    if (fd < 0) return -1;
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -1;
#ifdef __APPLE__
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#else
    flags = fcntl(fd, F_GETFD);
    if (flags < 0) return -1;
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) return -1;
#endif
    return 0;
  };
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  if (SetNonblockCloexec(fd) < 0) { close(fd); return -1; }
  return fd;
#endif
}

static bool ResolveHost(const char *host, int port, struct sockaddr_in *addr) {
  memset(addr, 0, sizeof(*addr));
  if (inet_pton(AF_INET, host, &addr->sin_addr) == 1) {
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    return true;
  }

  struct addrinfo hints = {};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *resultList = nullptr;
  char portStr[16];
  snprintf(portStr, sizeof(portStr), "%d", port);

  int rc = getaddrinfo(host, portStr, &hints, &resultList);
  if (rc != 0 || resultList == nullptr) {
    if (resultList) freeaddrinfo(resultList);
    return false;
  }

  memcpy(addr, resultList->ai_addr, sizeof(struct sockaddr_in));
  freeaddrinfo(resultList);
  return true;
}

int SocketTcpConnect(const char *host, int port) {
  struct sockaddr_in addr;
  if (!ResolveHost(host, port, &addr)) return -1;

  int fd = SocketCreateNonBlocking();
  if (fd < 0) return -1;

  int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
  if (rc < 0 && errno != EINPROGRESS) {
    close(fd);
    return -1;
  }

  return fd;
}

int SocketTcpWrite(int fd, const char *data, int len) {
  return (int)write(fd, data, (size_t)len);
}

void SocketTcpClose(int fd) {
  if (fd >= 0) close(fd);
}

int SocketTcpListen(const char *host, int port) {
  int fd = SocketCreateNonBlocking();
  if (fd < 0) return -1;

  int optval = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  inet_pton(AF_INET, host, &addr.sin_addr);

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    close(fd);
    return -1;
  }

  if (listen(fd, SOMAXCONN) < 0) {
    close(fd);
    return -1;
  }

  return fd;
}

int SocketTcpAccept(int listenFd) {
  struct sockaddr_in clientAddr;
  socklen_t addrlen = sizeof(clientAddr);
  int clientFd = accept(listenFd, (struct sockaddr *)&clientAddr, &addrlen);
  if (clientFd < 0) return -1;

  int flags = fcntl(clientFd, F_GETFL, 0);
  fcntl(clientFd, F_SETFL, flags | O_NONBLOCK);
  return clientFd;
}

int SocketUdpBind(const char *host, int port) {
  int fd = UdpCreateNonBlocking();
  if (fd < 0) return -1;

  int optval = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  inet_pton(AF_INET, host, &addr.sin_addr);

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    close(fd);
    return -1;
  }

  return fd;
}

int SocketUdpSendto(int fd, const char *data, int len,
                     const char *host, int port) {
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) return -1;

  return (int)sendto(fd, data, (size_t)len, 0,
                      (struct sockaddr *)&addr, sizeof(addr));
}

void SocketUdpClose(int fd) {
  if (fd >= 0) close(fd);
}

struct DnsResolveCtx {
  void (*cb)(void *ctx, const char *result);
  void *userCtx;
  LangModuleApi *api;
};

struct DnsPostData {
  void (*cb)(void *ctx, const char *result);
  void *userCtx;
  char *ipStr;
};

static void DnsResolveCallback(void *ptr) {
  auto *pd = (DnsPostData *)ptr;
  if (pd->cb) pd->cb(pd->userCtx, pd->ipStr);
  free(pd->ipStr);
  free(pd);
}

static void RunDnsResolve(DnsResolveCtx *dnsCtx, const char *hostnameCopy) {
  struct addrinfo hints = {};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *resultList = nullptr;

  char *ipStr = nullptr;
  int rc = getaddrinfo(hostnameCopy, nullptr, &hints, &resultList);
  if (rc == 0 && resultList != nullptr) {
    struct sockaddr_in *addr = (struct sockaddr_in *)resultList->ai_addr;
    char buf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr->sin_addr, buf, INET_ADDRSTRLEN);
    ipStr = strdup(buf);
    freeaddrinfo(resultList);
  }

  free((void *)hostnameCopy);

  LangModuleApi *api = dnsCtx->api;

  auto *pd = (DnsPostData *)calloc(1, sizeof(DnsPostData));
  if (pd == nullptr) {
    free(ipStr);
    free(dnsCtx);
    return;
  }
  pd->cb = dnsCtx->cb;
  pd->userCtx = dnsCtx->userCtx;
  pd->ipStr = ipStr;
  free(dnsCtx);

  api->PostEventLoopCallback(api->GetEventLoop(), DnsResolveCallback, pd);
}

void SocketDnsResolve(const char *hostname, LangModuleApi *api,
                       void (*cb)(void *ctx, const char *result), void *ctx) {
  auto *dnsCtx = (DnsResolveCtx *)calloc(1, sizeof(DnsResolveCtx));
  dnsCtx->cb = cb;
  dnsCtx->userCtx = ctx;
  dnsCtx->api = api;

  char *hostnameCopy = strdup(hostname);
  std::thread(RunDnsResolve, dnsCtx, hostnameCopy).detach();
}

// --- Async TCP Connect (background thread) ---

struct TcpConnectTask {
  LangModuleApi *api;
  void (*cb)(void *ctx, int fd);
  void *userCtx;
  char *host;
  int port;
};

struct TcpConnectPostData {
  void (*cb)(void *ctx, int fd);
  void *userCtx;
  int fd;
};

static void TcpConnectPostedCallback(void *ptr) {
  auto *pd = (TcpConnectPostData *)ptr;
  if (pd->cb) pd->cb(pd->userCtx, pd->fd);
  free(pd);
}

static void RunTcpConnectTask(TcpConnectTask *task) {
  int fd = SocketTcpConnect(task->host, task->port);

  auto *pd = (TcpConnectPostData *)calloc(1, sizeof(TcpConnectPostData));
  if (pd == nullptr) {
    if (fd >= 0) close(fd);
    free(task->host);
    free(task);
    return;
  }
  pd->cb = task->cb;
  pd->userCtx = task->userCtx;
  pd->fd = fd;
  free(task->host);

  LangModuleApi *api = task->api;
  free(task);

  api->PostEventLoopCallback(api->GetEventLoop(),
                              TcpConnectPostedCallback, pd);
}

void SocketTcpConnectAsync(const char *host, int port, LangModuleApi *api,
                            void (*cb)(void *ctx, int fd), void *userCtx) {
  auto *task = (TcpConnectTask *)calloc(1, sizeof(TcpConnectTask));
  task->api = api;
  task->cb = cb;
  task->userCtx = userCtx;
  task->host = strdup(host);
  task->port = port;

  std::thread(RunTcpConnectTask, task).detach();
}
