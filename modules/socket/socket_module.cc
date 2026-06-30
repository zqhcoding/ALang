#include "socket_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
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
  api->RegisterFunction(api, "udpSendto", (LangNativeFunc)SocketUdpSendto, 4);
  api->RegisterFunction(api, "udpRecvfrom", (LangNativeFunc)SocketUdpRecvfrom, 1);
  api->RegisterFunction(api, "udpClose", (LangNativeFunc)SocketUdpClose, 1);

  return 0;
}
