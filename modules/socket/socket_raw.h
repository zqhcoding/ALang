#ifndef __SOCKET_RAW_H__
#define __SOCKET_RAW_H__

#include <atomic>

#include "lang_module.h"
#include <stdint.h>

// Outcome codes for SocketTcpConnectEx; also the fd slot delivered to the
// async connect callback.
#define SOCK_CONNECT_OK 0          // fd delivered valid
#define SOCK_CONNECT_ERR_DNS 1     // hostname could not be resolved
#define SOCK_CONNECT_ERR_SOCKET 2  // socket() failed
#define SOCK_CONNECT_ERR_START 3   // connect() failed immediately (non-EINPROGRESS)

int SocketTcpConnect(const char *host, int port);
// Starts a non-blocking connect, distinguishing failure causes.
// On success returns a valid fd (>= 0). On failure returns -1 and writes one
// of the SOCK_CONNECT_ERR_* codes to *err.
// cancelFlag: optional (may be null) pointer to an atomic int the caller
// sets non-zero to abandon the pending connect (the timeout timer closes the
// fd; the worker must not touch the fd afterwards). On Windows the worker
// waits for FD_CONNECT here because the libhv select watcher reports a
// connecting socket as writable with SO_ERROR == 0, which misclassifies
// refused connections as successful.
int SocketTcpConnectEx(const char *host, int port, int *err, const std::atomic<int> *cancelFlag);
int SocketTcpWrite(int fd, const char *data, int len);
void RawTcpClose(int fd);

int SocketTcpListen(const char *host, int port);
int SocketTcpAccept(int listenFd);

// Best-effort TCP_NODELAY on a connected socket: request-response protocols
// otherwise interact with Nagle + delayed ACK and observe multi-tens-of-ms
// stalls. Failure is non-fatal (same standing as the SO_REUSEADDR call).
void SocketTcpSetNoDelay(int fd);

int SocketUdpBind(const char *host, int port);
int SocketUdpSendto(int fd, const char *data, int len, const char *host, int port);
void RawUdpClose(int fd);

void SocketDnsResolve(const char *hostname, LangModuleApi *api, void (*cb)(void *ctx, const char *result), void *ctx);

// Async connect: resolves DNS + creates socket + starts non-blocking connect
// in a background thread. Posts result back via event loop callback.
// cb(ctx, fd, err) is called on the event loop thread. On success fd >= 0 and
// err == SOCK_CONNECT_OK. On failure fd < 0 and err is one of the
// SOCK_CONNECT_ERR_* codes. The connect-refused/timeout outcome is determined
// later at EPOLLOUT time (SO_ERROR), not reported through this callback.
void SocketTcpConnectAsync(const char *host, int port, LangModuleApi *api, void (*cb)(void *ctx, int fd, int err),
                           void *userCtx, const std::atomic<int> *cancelFlag);

#endif
