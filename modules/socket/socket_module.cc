#include "socket_adapter.h"
#include "lang_module.h"

#ifdef _WIN32
#include <winsock2.h>
#endif

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef _WIN32
  WSADATA wsaData;
  WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif

  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "dnsResolve", (LangNativeFunc)SocketDnsResolve, 1);
  api->RegisterFunction(api, "tcpListen", (LangNativeFunc)SocketTcpListen, 3);
  api->RegisterFunction(api, "tcpConnect", (LangNativeFunc)SocketTcpConnect, 2);
  api->RegisterFunction(api, "tcpSend", (LangNativeFunc)SocketTcpSend, 2);
  api->RegisterFunction(api, "tcpRecv", (LangNativeFunc)SocketTcpRecv, 1);
  api->RegisterFunction(api, "tcpClose", (LangNativeFunc)SocketTcpClose, 1);
  api->RegisterFunction(api, "udpBind", (LangNativeFunc)SocketUdpBind, 2);
  api->RegisterFunction(api, "udpSendTo", (LangNativeFunc)SocketUdpSendto, 4);
  api->RegisterFunction(api, "udpRecvFrom", (LangNativeFunc)SocketUdpRecvfrom, 1);
  api->RegisterFunction(api, "udpClose", (LangNativeFunc)SocketUdpClose, 1);

  return 0;
}
