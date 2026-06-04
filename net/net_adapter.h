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
#include "../lang/api/alang_module.h"

// Decoupling boundary: maps alang concepts to libhv via net_hv calls.
// VM and net_module only call adapter functions — never net_hv directly.

// Event loop integration
void NetAdapterBlockingPump(void *ctx);
void NetAdapterResumeCoro(void *api, void *hf, void *io_context);

// Timer/sleep
alang_slot_t NetSleep(alang_module_api_t *api, alang_slot_t *args, int argc);

// DNS resolution
alang_slot_t NetDnsResolve(alang_module_api_t *api, alang_slot_t *args, int argc);

// TCP
alang_slot_t NetTcpListen(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetTcpConnect(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetTcpSend(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetTcpRecv(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetTcpClose(alang_module_api_t *api, alang_slot_t *args, int argc);

// UDP
alang_slot_t NetUdpBind(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetUdpSendto(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetUdpRecvfrom(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetUdpClose(alang_module_api_t *api, alang_slot_t *args, int argc);

// HTTP client
alang_slot_t NetHttpGet(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetHttpPost(alang_module_api_t *api, alang_slot_t *args, int argc);

// HTTP server
alang_slot_t NetHttpServe(alang_module_api_t *api, alang_slot_t *args, int argc);
alang_slot_t NetHttpClose(alang_module_api_t *api, alang_slot_t *args, int argc);

#endif  // __NET_ADAPTER_H__