#include "socket_adapter.h"
#include "lang_module.h"

#ifdef _WIN32
#include <winsock2.h>
#endif

// Named parameters for socket client functions. Registered via RegisterFunction
// so callers can pass timeouts as keyword arguments.
static const char *const kSocketTcpListenArgNames[] = {"host", "port", "manual"};
static const char *const kSocketTcpAcceptArgNames[] = {"listener", "timeout"};
static const char *const kSocketTcpConnectArgNames[] = {"host", "port", "timeout"};
static const char *const kSocketTcpRecvArgNames[] = {"conn", "timeout"};
static const char *const kSocketTcpRecvBytesArgNames[] = {"conn", "maxBytes", "timeout"};
static const char *const kSocketUdpRecvFromArgNames[] = {"handle", "timeout"};

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef _WIN32
  WSADATA wsaData;
  WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "dnsResolve", (LangNativeFunc)SocketDnsResolve, 1, nullptr);
  api->RegisterFunction(api, "tcpListen", (LangNativeFunc)SocketTcpListen, 3, kSocketTcpListenArgNames);
  api->RegisterFunction(api, "tcpAccept", (LangNativeFunc)SocketTcpAccept, 2, kSocketTcpAcceptArgNames);
  api->RegisterFunction(api, "tcpConnect", (LangNativeFunc)SocketTcpConnect, 3, kSocketTcpConnectArgNames);
  api->RegisterFunction(api, "tcpSend", (LangNativeFunc)SocketTcpSend, 2, nullptr);
  api->RegisterFunction(api, "tcpRecv", (LangNativeFunc)SocketTcpRecv, 2, kSocketTcpRecvArgNames);
  api->RegisterFunction(api, "tcpRecvBytes", (LangNativeFunc)SocketTcpRecvBytes, 3, kSocketTcpRecvBytesArgNames);
  api->RegisterFunction(api, "tcpClose", (LangNativeFunc)SocketTcpClose, 1, nullptr);
  api->RegisterFunction(api, "udpBind", (LangNativeFunc)SocketUdpBind, 2, nullptr);
  api->RegisterFunction(api, "udpSendTo", (LangNativeFunc)SocketUdpSendto, 4, nullptr);
  api->RegisterFunction(api, "udpRecvFrom", (LangNativeFunc)SocketUdpRecvfrom, 2, kSocketUdpRecvFromArgNames);
  api->RegisterFunction(api, "udpClose", (LangNativeFunc)SocketUdpClose, 1, nullptr);

  return 0;
}
