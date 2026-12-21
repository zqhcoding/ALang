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
  {"dnsResolve", (LangNativeFunc)SocketDnsResolve, nullptr, 1, nullptr},
  {"tcpListen", (LangNativeFunc)SocketTcpListen, nullptr, 3, kSocketTcpListenArgNames},
  {"tcpAccept", (LangNativeFunc)SocketTcpAccept, nullptr, 2, kSocketTcpAcceptArgNames},
  {"tcpConnect", (LangNativeFunc)SocketTcpConnect, nullptr, 3, kSocketTcpConnectArgNames},
  {"tcpSend", (LangNativeFunc)SocketTcpSend, nullptr, 2, nullptr},
  {"tcpRecv", (LangNativeFunc)SocketTcpRecv, nullptr, 2, kSocketTcpRecvArgNames},
  {"tcpRecvBytes", (LangNativeFunc)SocketTcpRecvBytes, nullptr, 3, kSocketTcpRecvBytesArgNames},
  {"tcpClose", (LangNativeFunc)SocketTcpClose, nullptr, 1, nullptr},
  {"udpBind", (LangNativeFunc)SocketUdpBind, nullptr, 2, nullptr},
  {"udpSendTo", (LangNativeFunc)SocketUdpSendto, nullptr, 4, nullptr},
  {"udpRecvFrom", (LangNativeFunc)SocketUdpRecvfrom, nullptr, 2, kSocketUdpRecvFromArgNames},
  {"udpClose", (LangNativeFunc)SocketUdpClose, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef _WIN32
  WSADATA wsaData;
  WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Domain-table readiness: this module reads the VM environment table
  // (Wrap/Unwrap). A VM built against an older header has a shorter table;
  // refuse to load instead of reading entries it never set.
  if (!LangTableReady(api->Vm(api), sizeof(LangVmApi))) {
    return 1;
  }

  if (!LangTableReady(api->Coro(api), sizeof(LangCoroApi))) {
    return 1;
  }

  api->RegisterFunctions(api, kSocketFunctions);

  return 0;
}
