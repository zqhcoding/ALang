#ifndef __SOCKET_ADAPTER_H__
#define __SOCKET_ADAPTER_H__

#include "socket_context.h"
#include "lang_module.h"

LangSlot SocketDnsResolve(LangModuleApi *api, LangSlot *args, int argc);

LangSlot SocketTcpListen(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketTcpAccept(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketTcpConnect(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketTcpSend(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketTcpRecv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketTcpRecvBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketTcpClose(LangModuleApi *api, LangSlot *args, int argc);

LangSlot SocketUdpBind(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketUdpSendto(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketUdpRecvfrom(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SocketUdpClose(LangModuleApi *api, LangSlot *args, int argc);

#endif
