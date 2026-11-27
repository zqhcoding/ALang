#include "socket_adapter.h"
#include "lang_module.h"

#ifdef _WIN32
#include <winsock2.h>
#endif

// Named parameters for socket client functions. Registered via RegisterFunctionN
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

  api->RegisterFunctionN(api, "dnsResolve", (LangNativeFunc)SocketDnsResolve, 1, nullptr);
  api->RegisterFunctionN(api, "tcpListen", (LangNativeFunc)SocketTcpListen, 3, kSocketTcpListenArgNames);
  api->RegisterFunctionN(api, "tcpAccept", (LangNativeFunc)SocketTcpAccept, 2, kSocketTcpAcceptArgNames);
  api->RegisterFunctionN(api, "tcpConnect", (LangNativeFunc)SocketTcpConnect, 3, kSocketTcpConnectArgNames);
  api->RegisterFunctionN(api, "tcpSend", (LangNativeFunc)SocketTcpSend, 2, nullptr);
  api->RegisterFunctionN(api, "tcpRecv", (LangNativeFunc)SocketTcpRecv, 2, kSocketTcpRecvArgNames);
  api->RegisterFunctionN(api, "tcpRecvBytes", (LangNativeFunc)SocketTcpRecvBytes, 3, kSocketTcpRecvBytesArgNames);
  api->RegisterFunctionN(api, "tcpClose", (LangNativeFunc)SocketTcpClose, 1, nullptr);
  api->RegisterFunctionN(api, "udpBind", (LangNativeFunc)SocketUdpBind, 2, nullptr);
  api->RegisterFunctionN(api, "udpSendTo", (LangNativeFunc)SocketUdpSendto, 4, nullptr);
  api->RegisterFunctionN(api, "udpRecvFrom", (LangNativeFunc)SocketUdpRecvfrom, 2, kSocketUdpRecvFromArgNames);
  api->RegisterFunctionN(api, "udpClose", (LangNativeFunc)SocketUdpClose, 1, nullptr);

  return 0;
}
