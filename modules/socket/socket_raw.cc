#include "posix_compat.h"
#include "socket_raw.h"

#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <thread>

#ifdef _WIN32
#define _WIN32_WINNT 0x0602
#include <winsock2.h>
#include <ws2tcpip.h>
#include <afunix.h>
#include <mswsock.h>
#include <windows.h>
#else
#include <cerrno>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#define FROM_SOCK(s) ((int)(intptr_t)(s))
#define TO_SOCK(fd) ((SOCKET)(intptr_t)(fd))
#define SOCK_CLOSE(fd) closesocket(fd)
#define SOCK_WRITE(fd, buf, len) send(fd, (const char *)(buf), (int)(len), 0)
#define SOCK_READ(fd, buf, len) recv(fd, (char *)(buf), (int)(len), 0)
#define SOCK_ERRNO WSAGetLastError()
#define IS_EAGAIN(e) ((e) == WSAEWOULDBLOCK)
#define IS_EINPROGRESS(e) ((e) == WSAEWOULDBLOCK)
typedef SOCKET sock_t;
#define SOCK_INVALID INVALID_SOCKET
#define SOCK_VALID(s) ((s) != INVALID_SOCKET)
#else
#define FROM_SOCK(s) (s)
#define TO_SOCK(fd) (fd)
#define SOCK_CLOSE(fd) close(fd)
// Linux has no SO_NOSIGPIPE; MSG_NOSIGNAL on each send is the per-call
// equivalent. Without it, a write after the peer sent RST raises SIGPIPE
// and kills the whole process.
#ifdef __linux__
#define SOCK_WRITE(fd, buf, len) send(fd, (buf), (size_t)(len), MSG_NOSIGNAL)
#else
#define SOCK_WRITE(fd, buf, len) write(fd, (buf), (size_t)(len))
#endif
#define SOCK_READ(fd, buf, len) read(fd, (buf), (size_t)(len))
#define SOCK_ERRNO errno
#define IS_EAGAIN(e) ((e) == EAGAIN || (e) == EWOULDBLOCK)
#define IS_EINPROGRESS(e) ((e) == EINPROGRESS)
typedef int sock_t;
#define SOCK_INVALID (-1)
#define SOCK_VALID(s) ((s) >= 0)
#endif

static sock_t SocketCreateNonBlocking(void) {
#ifdef __linux__
  sock_t fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  return fd;
#elif defined(_WIN32)
  sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  u_long mode = 1;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0) {
    SOCK_CLOSE(fd);
    return SOCK_INVALID;
  }
  return fd;
#else
  auto SetNonblockCloexec = [](sock_t fd) -> int {
    if (!SOCK_VALID(fd)) {
      return -1;
    }
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
      return -1;
    }
#ifdef __APPLE__
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#else
    flags = fcntl(fd, F_GETFD);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
      return -1;
    }
#endif
    return 0;
  };
  sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  if (SetNonblockCloexec(fd) < 0) {
    SOCK_CLOSE(fd);
    return SOCK_INVALID;
  }
  return fd;
#endif
}

int SocketUnixPathLimit(void) {
  struct sockaddr_un sunAddr;
  (void)sunAddr;
  return (int)(sizeof(sunAddr.sun_path) - 1);
}

static sock_t SocketUnixCreateNonBlocking(void) {
#ifdef __linux__
  sock_t fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  return fd;
#elif defined(_WIN32)
  sock_t fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  u_long mode = 1;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0) {
    SOCK_CLOSE(fd);
    return SOCK_INVALID;
  }
  return fd;
#else
  auto SetNonblockCloexec = [](sock_t fd) -> int {
    if (!SOCK_VALID(fd)) {
      return -1;
    }
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
      return -1;
    }
#ifdef __APPLE__
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#else
    flags = fcntl(fd, F_GETFD);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
      return -1;
    }
#endif
    return 0;
  };
  sock_t fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  if (SetNonblockCloexec(fd) < 0) {
    SOCK_CLOSE(fd);
    return SOCK_INVALID;
  }
  return fd;
#endif
}

static sock_t UdpCreateNonBlocking(void) {
#ifdef __linux__
  sock_t fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (!SOCK_VALID(fd)) return SOCK_INVALID;
  return fd;
#elif defined(_WIN32)
  sock_t fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (!SOCK_VALID(fd)) return SOCK_INVALID;
  u_long mode = 1;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0) {
    SOCK_CLOSE(fd);
    return SOCK_INVALID;
  }
  return fd;
#else
  auto SetNonblockCloexec = [](sock_t fd) -> int {
    if (!SOCK_VALID(fd)) {
      return -1;
    }
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
      return -1;
    }
#ifdef __APPLE__
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#else
    flags = fcntl(fd, F_GETFD);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
      return -1;
    }
#endif
    return 0;
  };
  sock_t fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (!SOCK_VALID(fd)) {
    return SOCK_INVALID;
  }
  if (SetNonblockCloexec(fd) < 0) {
    SOCK_CLOSE(fd);
    return SOCK_INVALID;
  }
  return fd;
#endif
}

static bool ResolveHost(const char *host, int port, struct sockaddr_in *addr) {
  memset(addr, 0, sizeof(*addr));
  addr->sin_family = AF_INET;
  addr->sin_port = htons(port);

  if (inet_pton(AF_INET, host, &addr->sin_addr) == 1) {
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
    if (resultList) {
      freeaddrinfo(resultList);
    }
    return false;
  }

  memcpy(addr, resultList->ai_addr, sizeof(struct sockaddr_in));
  freeaddrinfo(resultList);
  return true;
}

static bool ResolveAddr(struct in_addr *dst, const char *host) {
  if (inet_pton(AF_INET, host, dst) == 1) {
    return true;
  }
  struct addrinfo hints = {};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *result = nullptr;
  if (getaddrinfo(host, nullptr, &hints, &result) == 0 && result != nullptr) {
    *dst = ((struct sockaddr_in *)result->ai_addr)->sin_addr;
    freeaddrinfo(result);
    return true;
  }
  dst->s_addr = INADDR_ANY;
  return false;
}

int SocketTcpConnect(const char *host, int port) {
  int err = 0;
  return SocketTcpConnectEx(host, port, &err, nullptr);
}

#ifdef _WIN32
// Waits for FD_CONNECT on a non-blocking socket whose connect() is in
// progress. The libhv select watcher reports a connecting socket as writable
// with SO_ERROR == 0 (Windows misreports writability while the connection is
// still in progress and local RSTs can take ~2s via SYN retransmission), so
// waiting here - on the worker thread that owns the wait - gives the reliable
// completion signal with the real error code. Returns FROM_SOCK(s) on
// success; -1 with *err set on failure or cancellation. The cancel flag makes
// the wait abandon WITHOUT touching the socket: the timeout timer closed the
// fd and owns its cleanup.
static int WaitWindowsFdConnect(sock_t s, int *err, const std::atomic<int> *cancelFlag) {
  WSAEVENT ev = WSACreateEvent();
  if (ev == WSA_INVALID_EVENT) {
    if (err) {
      *err = WSA_NOT_ENOUGH_MEMORY;
    }
    SOCK_CLOSE(s);
    return -1;
  }
  if (WSAEventSelect(s, ev, FD_CONNECT) != 0) {
    int wsaErr = WSAGetLastError();
    WSACloseEvent(ev);
    if (err) {
      *err = wsaErr;
    }
    SOCK_CLOSE(s);
    return -1;
  }
  for (;;) {
    DWORD w = WSAWaitForMultipleEvents(1, &ev, FALSE, 50, FALSE);
    if (cancelFlag != nullptr && cancelFlag->load() != 0) {
      // The timeout timer closed the fd; it owns cleanup. Just drop our
      // event object without touching the socket.
      WSACloseEvent(ev);
      if (err) {
        *err = SOCK_CONNECT_ERR_START;
      }
      return -1;
    }
    if (w == WSA_WAIT_EVENT_0) {
      WSANETWORKEVENTS ne;
      if (WSAEnumNetworkEvents(s, ev, &ne) != 0) {
        int wsaErr = WSAGetLastError();
        WSACloseEvent(ev);
        if (err) {
          *err = wsaErr;
        }
        SOCK_CLOSE(s);
        return -1;
      }
      if (ne.lNetworkEvents & FD_CONNECT) {
        int connErr = ne.iErrorCode[FD_CONNECT_BIT];
        WSAEventSelect(s, nullptr, 0);  // detach events before returning
        // Detaching can return the socket to blocking mode; the event loop
        // below relies on non-blocking reads (WSAEWOULDBLOCK handling).
        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        WSACloseEvent(ev);
        if (connErr != 0) {
          if (err) {
            *err = connErr;
          }
          SOCK_CLOSE(s);
          return -1;
        }
        if (err) {
          *err = SOCK_CONNECT_OK;
        }
        return FROM_SOCK(s);
      }
      // Spurious wakeup without FD_CONNECT: keep waiting.
      continue;
    }
    if (w == WSA_WAIT_FAILED) {
      int wsaErr = WSAGetLastError();
      WSACloseEvent(ev);
      if (err) {
        *err = wsaErr;
      }
      SOCK_CLOSE(s);
      return -1;
    }
    // WSA_WAIT_TIMEOUT: loop to re-check the cancel flag.
  }
}
#endif

int SocketTcpConnectEx(const char *host, int port, int *err, const std::atomic<int> *cancelFlag) {
  struct sockaddr_in addr;
  if (!ResolveHost(host, port, &addr)) {
    if (err) {
      *err = SOCK_CONNECT_ERR_DNS;
    }
    return -1;
  }

  sock_t s = SocketCreateNonBlocking();
  if (!SOCK_VALID(s)) {
    if (err) {
      *err = SOCK_CONNECT_ERR_SOCKET;
    }
    return -1;
  }

  int rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
  if (rc < 0 && !IS_EINPROGRESS(SOCK_ERRNO)) {
    // Immediate failure: report the platform error code so the adapter can
    // map it to the typed exception subclass (ConnectionRefusedError etc.).
    if (err) {
      *err = SOCK_ERRNO;
    }
    SOCK_CLOSE(s);
    return -1;
  }

#ifdef _WIN32
  return WaitWindowsFdConnect(s, err, cancelFlag);
#endif

  if (err) {
    *err = SOCK_CONNECT_OK;
  }
  return FROM_SOCK(s);
}

int SocketUnixConnectEx(const char *path, int *err, const std::atomic<int> *cancelFlag) {
  sock_t s = SocketUnixCreateNonBlocking();
  if (!SOCK_VALID(s)) {
    // Windows reports WSAEAFNOSUPPORT below Windows 10 1803: no AF_UNIX.
    if (err) {
      *err = SOCK_ERRNO;
    }
    return -1;
  }
  struct sockaddr_un addr;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

  int rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
  if (rc < 0 && !IS_EINPROGRESS(SOCK_ERRNO)) {
    if (err) {
      *err = SOCK_ERRNO;
    }
    SOCK_CLOSE(s);
    return -1;
  }

#ifdef _WIN32
  return WaitWindowsFdConnect(s, err, cancelFlag);
#endif

  if (err) {
    *err = SOCK_CONNECT_OK;
  }
  return FROM_SOCK(s);
}

int SocketTcpWrite(int fd, const char *data, int len) { return (int)SOCK_WRITE(TO_SOCK(fd), data, len); }

void RawTcpClose(int fd) {
  if (fd >= 0) {
    SOCK_CLOSE(TO_SOCK(fd));
  }
}

int SocketTcpListen(const char *host, int port) {
  sock_t s = SocketCreateNonBlocking();
  if (!SOCK_VALID(s)) {
    return -1;
  }

  int optval = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&optval, sizeof(optval));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  // A host the resolver cannot turn into an address must fail the listen:
  // falling back to INADDR_ANY would bind every interface while the caller
  // (and any gate rule) judged the request by the unresolvable name.
  if (!ResolveAddr(&addr.sin_addr, host)) {
    SOCK_CLOSE(s);
    return -2;
  }

  if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
#ifdef _WIN32
    int e = WSAGetLastError();
    SOCK_CLOSE(s);
    WSASetLastError(e);
#else
    int e = errno;
    SOCK_CLOSE(s);
    errno = e;
#endif
    return -1;
  }

  if (listen(s, SOMAXCONN) < 0) {
#ifdef _WIN32
    int e = WSAGetLastError();
    SOCK_CLOSE(s);
    WSASetLastError(e);
#else
    int e = errno;
    SOCK_CLOSE(s);
    errno = e;
#endif
    return -1;
  }

  return FROM_SOCK(s);
}

int SocketTcpAccept(int listenFd) {
  struct sockaddr_in clientAddr;
#ifdef _WIN32
  int addrlen = sizeof(clientAddr);
  sock_t clientFd = accept(TO_SOCK(listenFd), (struct sockaddr *)&clientAddr, &addrlen);
  if (!SOCK_VALID(clientFd)) {
    return -1;
  }
  // Accept sockets must not leak into child processes: an inherited
  // connection fd keeps its peer's data readable inside a spawn child that
  // never closes it, and the parent's close then never reaches the wire.
  SetHandleInformation((HANDLE)(intptr_t)clientFd, HANDLE_FLAG_INHERIT, 0);
  u_long mode = 1;
  ioctlsocket(clientFd, FIONBIO, &mode);
#else
  socklen_t addrlen = sizeof(clientAddr);
  // accept4 with SOCK_CLOEXEC closes the accept-to-mark race; plain accept
  // plus an explicit FD_CLOEXEC fcntl covers platforms without accept4.
  // Either way the connection fd must not leak into child processes: an
  // inherited fd keeps the peer's bytes readable inside a spawn child that
  // never closes it, and the parent's close then never reaches the wire.
#ifdef __APPLE__
  sock_t clientFd = accept(listenFd, (struct sockaddr *)&clientAddr, &addrlen);
#else
  sock_t clientFd = accept4(listenFd, (struct sockaddr *)&clientAddr, &addrlen, SOCK_CLOEXEC);
#endif
  if (!SOCK_VALID(clientFd)) {
    return -1;
  }
  int flags = fcntl(clientFd, F_GETFL, 0);
  fcntl(clientFd, F_SETFL, flags | O_NONBLOCK);
  int fdFlags = fcntl(clientFd, F_GETFD, 0);
  if (fdFlags >= 0) {
    fcntl(clientFd, F_SETFD, fdFlags | FD_CLOEXEC);
  }
#endif
  return FROM_SOCK(clientFd);
}

void SocketTcpSetNoDelay(int fd) {
  int optval = 1;
#ifdef _WIN32
  setsockopt(TO_SOCK(fd), IPPROTO_TCP, TCP_NODELAY, (const char *)&optval, sizeof(optval));
#else
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &optval, sizeof(optval));
#endif
}

int SocketUdpBind(const char *host, int port) {
  sock_t s = UdpCreateNonBlocking();
  if (!SOCK_VALID(s)) {
    return -1;
  }

  // No SO_REUSEADDR here: datagram endpoints follow the POSIX bind contract
  // (a second bind to the same address:port fails with EADDRINUSE), so a
  // wildcard binding and a specific-address binding cannot silently share
  // one port and split the datagram stream between two handles.

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  // Same fail-closed contract as tcpListen: an unresolvable bind host must
  // not silently widen to every interface.
  if (!ResolveAddr(&addr.sin_addr, host)) {
    SOCK_CLOSE(s);
    return -2;
  }

  if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
#ifdef _WIN32
    int e = WSAGetLastError();
    SOCK_CLOSE(s);
    WSASetLastError(e);
#else
    int e = errno;
    SOCK_CLOSE(s);
    errno = e;
#endif
    return -1;
  }

  return FROM_SOCK(s);
}

int SocketUdpSendto(int fd, const char *data, int len, const char *host, int port) {
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (!ResolveAddr(&addr.sin_addr, host)) {
    // Distinguish DNS failure (-2) from a send() system error (-1) so the
    // adapter can throw DnsError vs OSError.
    return -2;
  }

#ifdef __linux__
  // Same SIGPIPE discipline as SOCK_WRITE: datagram sends must not raise
  // SIGPIPE either (Linux lacks SO_NOSIGPIPE).
  return (int)sendto(TO_SOCK(fd), data, (size_t)len, MSG_NOSIGNAL, (struct sockaddr *)&addr, sizeof(addr));
#else
  return (int)sendto(TO_SOCK(fd), data, (size_t)len, 0, (struct sockaddr *)&addr, sizeof(addr));
#endif
}

void RawUdpClose(int fd) {
  if (fd >= 0) {
    SOCK_CLOSE(TO_SOCK(fd));
  }
}

struct DnsResolveCtx {
  void (*cb)(void *ctx, const char *result);
  void *userCtx;
  LangModuleApi *api;
  // Teardown latch captured at submit time: this detached thread outlives
  // the VM and must not touch the api or the event loop once set.
  bool (*isShuttingDown)(LangModuleApi *);
};

struct DnsPostData {
  void (*cb)(void *ctx, const char *result);
  void *userCtx;
  char *ipStr;
};

static void DnsResolveCallback(LangModuleApi *, void *ptr) {
  auto *pd = (DnsPostData *)ptr;
  if (pd->cb) {
    pd->cb(pd->userCtx, pd->ipStr);
  }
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

  // Teardown latch captured at submit time: once the VM began destruction
  // (api structs, event loop, callback targets all freed or being freed)
  // this detached thread must not post. Drop our own allocations and exit.
  if (dnsCtx->isShuttingDown != nullptr && dnsCtx->isShuttingDown(dnsCtx->api)) {
    free(ipStr);
    free(dnsCtx);
    return;
  }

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

  api->loop->Post(api, DnsResolveCallback, pd);
}

void SocketDnsResolve(const char *hostname, LangModuleApi *api, void (*cb)(void *ctx, const char *result), void *ctx) {
  auto *dnsCtx = (DnsResolveCtx *)calloc(1, sizeof(DnsResolveCtx));
  dnsCtx->cb = cb;
  dnsCtx->userCtx = ctx;
  dnsCtx->api = api;
  dnsCtx->isShuttingDown = api->vm->IsVmShuttingDown;

  char *hostnameCopy = strdup(hostname);
  std::thread(RunDnsResolve, dnsCtx, hostnameCopy).detach();
}

// --- Async TCP Connect (background thread) ---

struct TcpConnectTask {
  LangModuleApi *api;
  void (*cb)(void *ctx, int fd, int err);
  void *userCtx;
  char *host;
  int port;
  const std::atomic<int> *cancelFlag;
  // Teardown latch captured at submit time: this detached thread outlives
  // the VM and must not touch the api or the event loop once set.
  bool (*isShuttingDown)(LangModuleApi *);
};

struct TcpConnectPostData {
  void (*cb)(void *ctx, int fd, int err);
  void *userCtx;
  int fd;
  int err;
};

static void TcpConnectPostedCallback(LangModuleApi *, void *ptr) {
  auto *pd = (TcpConnectPostData *)ptr;
  if (pd->cb) {
    pd->cb(pd->userCtx, pd->fd, pd->err);
  }
  free(pd);
}

static void RunTcpConnectTask(TcpConnectTask *task) {
  int err = SOCK_CONNECT_OK;
  int fd = SocketTcpConnectEx(task->host, task->port, &err, task->cancelFlag);

  // Teardown latch captured at submit time: once the VM began destruction
  // this detached thread must not post. Close our own fd and drop allocations.
  if (task->isShuttingDown != nullptr && task->isShuttingDown(task->api)) {
    if (fd >= 0) {
      RawTcpClose(fd);
    }
    free(task->host);
    free(task);
    return;
  }

  auto *pd = (TcpConnectPostData *)calloc(1, sizeof(TcpConnectPostData));
  if (pd == nullptr) {
    if (fd >= 0) {
      RawTcpClose(fd);
    }
    free(task->host);
    free(task);
    return;
  }
  pd->cb = task->cb;
  pd->userCtx = task->userCtx;
  pd->fd = fd;
  pd->err = err;
  free(task->host);

  LangModuleApi *api = task->api;
  free(task);

  api->loop->Post(api, TcpConnectPostedCallback, pd);
}

void SocketTcpConnectAsync(const char *host, int port, LangModuleApi *api, void (*cb)(void *ctx, int fd, int err),
                           void *userCtx, const std::atomic<int> *cancelFlag) {
  auto *task = (TcpConnectTask *)calloc(1, sizeof(TcpConnectTask));
  task->api = api;
  task->cb = cb;
  task->userCtx = userCtx;
  task->host = strdup(host);
  task->port = port;
  task->cancelFlag = cancelFlag;
  task->isShuttingDown = api->vm->IsVmShuttingDown;

  std::thread(RunTcpConnectTask, task).detach();
}

// --- Async Unix Connect (background thread) ---

struct UnixConnectTask {
  LangModuleApi *api;
  void (*cb)(void *ctx, int fd, int err);
  void *userCtx;
  char *path;
  const std::atomic<int> *cancelFlag;
  // Teardown latch captured at submit time: this detached thread outlives
  // the VM and must not touch the api or the event loop once set.
  bool (*isShuttingDown)(LangModuleApi *);
};

static void RunUnixConnectTask(UnixConnectTask *task) {
  int err = SOCK_CONNECT_OK;
  int fd = SocketUnixConnectEx(task->path, &err, task->cancelFlag);

  // Teardown latch captured at submit time: once the VM began destruction
  // this detached thread must not post. Close our own fd and drop allocations.
  if (task->isShuttingDown != nullptr && task->isShuttingDown(task->api)) {
    if (fd >= 0) {
      RawTcpClose(fd);
    }
    free(task->path);
    free(task);
    return;
  }

  auto *pd = (TcpConnectPostData *)calloc(1, sizeof(TcpConnectPostData));
  if (pd == nullptr) {
    if (fd >= 0) {
      RawTcpClose(fd);
    }
    free(task->path);
    free(task);
    return;
  }
  pd->cb = task->cb;
  pd->userCtx = task->userCtx;
  pd->fd = fd;
  pd->err = err;
  free(task->path);

  LangModuleApi *api = task->api;
  free(task);

  api->loop->Post(api, TcpConnectPostedCallback, pd);
}

void SocketUnixConnectAsync(const char *path, LangModuleApi *api, void (*cb)(void *ctx, int fd, int err), void *userCtx,
                            const std::atomic<int> *cancelFlag) {
  auto *task = (UnixConnectTask *)calloc(1, sizeof(UnixConnectTask));
  task->api = api;
  task->cb = cb;
  task->userCtx = userCtx;
  task->path = strdup(path);
  task->cancelFlag = cancelFlag;
  task->isShuttingDown = api->vm->IsVmShuttingDown;

  std::thread(RunUnixConnectTask, task).detach();
}
