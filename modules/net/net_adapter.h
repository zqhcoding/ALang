/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#ifndef __NET_ADAPTER_H__
#define __NET_ADAPTER_H__

#include "net_context.h"
#include "lang_module.h"

// Decoupling boundary: maps alang concepts to libhv via net_hv calls.
// VM and net_module only call adapter functions — never net_hv directly.

// Event loop integration
void NetAdapterBlockingPump(void *ctx);
void NetAdapterResumeCoro(void *api, void *hf, void *ioContext);

// Timer/sleep
LangSlot NetSleep(LangModuleApi *api, LangSlot *args, int argc);

// DNS resolution
LangSlot NetDnsResolve(LangModuleApi *api, LangSlot *args, int argc);

// TCP
LangSlot NetTcpListen(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetTcpConnect(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetTcpSend(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetTcpRecv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetTcpClose(LangModuleApi *api, LangSlot *args, int argc);

// UDP
LangSlot NetUdpBind(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetUdpSendto(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetUdpRecvfrom(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetUdpClose(LangModuleApi *api, LangSlot *args, int argc);

// HTTP client
LangSlot NetHttpGet(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetHttpPost(LangModuleApi *api, LangSlot *args, int argc);

// HTTP server
LangSlot NetHttpServe(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetHttpListenAndServe(LangModuleApi *api, LangSlot *args, int argc);
LangSlot NetHttpClose(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __NET_ADAPTER_H__