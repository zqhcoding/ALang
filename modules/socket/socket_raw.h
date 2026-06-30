#ifndef __SOCKET_RAW_H__
#define __SOCKET_RAW_H__

#include "lang_module.h"
#include <stdint.h>

int SocketTcpConnect(const char *host, int port);
int SocketTcpWrite(int fd, const char *data, int len);
void SocketTcpClose(int fd);

int SocketTcpListen(const char *host, int port);
int SocketTcpAccept(int listenFd);

int SocketUdpBind(const char *host, int port);
int SocketUdpSendto(int fd, const char *data, int len,
                     const char *host, int port);
void SocketUdpClose(int fd);

void SocketDnsResolve(const char *hostname, LangModuleApi *api,
                       void (*cb)(void *ctx, const char *result), void *ctx);

// Async connect: resolves DNS + creates socket + starts non-blocking connect
// in a background thread. Posts result back via event loop callback.
// cb(ctx, fd) is called on the event loop thread; fd < 0 on failure.
void SocketTcpConnectAsync(const char *host, int port, LangModuleApi *api,
                            void (*cb)(void *ctx, int fd), void *userCtx);

#endif
