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

static const LangFunctionReg kSocketFunctions[] = {
  {"dnsResolve", (LangNativeFunc)SocketDnsResolve, 1, nullptr},
  {"tcpListen", (LangNativeFunc)SocketTcpListen, 3, kSocketTcpListenArgNames},
  {"tcpAccept", (LangNativeFunc)SocketTcpAccept, 2, kSocketTcpAcceptArgNames},
  {"tcpConnect", (LangNativeFunc)SocketTcpConnect, 3, kSocketTcpConnectArgNames},
  {"tcpSend", (LangNativeFunc)SocketTcpSend, 2, nullptr},
  {"tcpRecv", (LangNativeFunc)SocketTcpRecv, 2, kSocketTcpRecvArgNames},
  {"tcpRecvBytes", (LangNativeFunc)SocketTcpRecvBytes, 3, kSocketTcpRecvBytesArgNames},
  {"tcpClose", (LangNativeFunc)SocketTcpClose, 1, nullptr},
  {"udpBind", (LangNativeFunc)SocketUdpBind, 2, nullptr},
  {"udpSendTo", (LangNativeFunc)SocketUdpSendto, 4, nullptr},
  {"udpRecvFrom", (LangNativeFunc)SocketUdpRecvfrom, 2, kSocketUdpRecvFromArgNames},
  {"udpClose", (LangNativeFunc)SocketUdpClose, 1, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef _WIN32
  WSADATA wsaData;
  WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kSocketFunctions);

  return 0;
}
