#ifndef __SOCKET_ADAPTER_H__
#define __SOCKET_ADAPTER_H__

#include "socket_context.h"
#include "lang_module.h"

LangSlot SocketDnsResolve(LangModuleApi *api, void *data, const LangSlot *args, int argc);

LangSlot SocketTcpListen(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketTcpAccept(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketTcpConnect(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketUnixConnect(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketTcpSend(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketTcpRecv(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketTcpRecvBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketTcpClose(LangModuleApi *api, void *data, const LangSlot *args, int argc);

LangSlot SocketUdpBind(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketUdpSendto(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketUdpRecvfrom(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SocketUdpClose(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif
