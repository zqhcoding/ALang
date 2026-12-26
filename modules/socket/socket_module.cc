#include "socket_adapter.h"
#include "lang_module.h"

#ifdef _WIN32
#include <winsock2.h>
#endif

// Named parameters for socket client functions. Registered with parameter names
// so callers can pass timeouts as keyword arguments.
static const char *const kSocketTcpListenArgNames[] = {"host", "port", "manual"};
static const char *const kSocketTcpAcceptArgNames[] = {"listener", "timeout"};
static const char *const kSocketTcpConnectArgNames[] = {"host", "port", "timeout"};
static const char *const kSocketUnixConnectArgNames[] = {"path", "timeout"};
static const char *const kSocketTcpRecvArgNames[] = {"conn", "timeout"};
static const char *const kSocketTcpRecvBytesArgNames[] = {"conn", "maxBytes", "timeout"};
static const char *const kSocketUdpRecvFromArgNames[] = {"handle", "timeout"};

static const LangFunctionReg kSocketFunctions[] = {
  LANG_FUNC("dnsResolve", (LangNativeFunc)SocketDnsResolve, nullptr, 1, nullptr),
  LANG_FUNC("tcpListen", (LangNativeFunc)SocketTcpListen, nullptr, 3, kSocketTcpListenArgNames),
  LANG_FUNC("tcpAccept", (LangNativeFunc)SocketTcpAccept, nullptr, 2, kSocketTcpAcceptArgNames),
  LANG_FUNC("tcpConnect", (LangNativeFunc)SocketTcpConnect, nullptr, 3, kSocketTcpConnectArgNames),
  LANG_FUNC("unixConnect", (LangNativeFunc)SocketUnixConnect, nullptr, 2, kSocketUnixConnectArgNames),
  LANG_FUNC("tcpSend", (LangNativeFunc)SocketTcpSend, nullptr, 2, nullptr),
  LANG_FUNC("tcpRecv", (LangNativeFunc)SocketTcpRecv, nullptr, 2, kSocketTcpRecvArgNames),
  LANG_FUNC("tcpRecvBytes", (LangNativeFunc)SocketTcpRecvBytes, nullptr, 3, kSocketTcpRecvBytesArgNames),
  LANG_FUNC("tcpClose", (LangNativeFunc)SocketTcpClose, nullptr, 1, nullptr),
  LANG_FUNC("udpBind", (LangNativeFunc)SocketUdpBind, nullptr, 2, nullptr),
  LANG_FUNC("udpSendTo", (LangNativeFunc)SocketUdpSendto, nullptr, 4, nullptr),
  LANG_FUNC("udpRecvFrom", (LangNativeFunc)SocketUdpRecvfrom, nullptr, 2, kSocketUdpRecvFromArgNames),
  LANG_FUNC("udpClose", (LangNativeFunc)SocketUdpClose, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
#ifdef _WIN32
  WSADATA wsaData;
  WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

  if (LANG_REGISTER_FUNCTIONS(api, kSocketFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
