/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include "net_adapter.h"
#include "../lang/api/lang_module.h"

#include <hv/hlog.h>

AL_API int LangModuleInit(LangModuleApi *api) {
#ifndef ENABLE_LIBHV_LOG
  // Suppress libhv default file logger (creates libhv.YYYYMMDD.log in CWD)
  hlog_disable();
#endif
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register blocking pump — VM calls this when all coroutines are I/O-waiting
  api->RegisterBlockingPump(api, NetAdapterBlockingPump, nullptr);

  // Register net functions
  api->RegisterFunction(api, "sleep", (LangNativeFunc)NetSleep, 1);
  api->RegisterFunction(api, "dns_resolve", (LangNativeFunc)NetDnsResolve, 1);
  api->RegisterFunction(api, "tcp_listen", (LangNativeFunc)NetTcpListen, 3);
  api->RegisterFunction(api, "tcp_connect", (LangNativeFunc)NetTcpConnect, 2);
  api->RegisterFunction(api, "tcp_send", (LangNativeFunc)NetTcpSend, 2);
  api->RegisterFunction(api, "tcp_recv", (LangNativeFunc)NetTcpRecv, 1);
  api->RegisterFunction(api, "tcp_close", (LangNativeFunc)NetTcpClose, 1);
  api->RegisterFunction(api, "udp_bind", (LangNativeFunc)NetUdpBind, 2);
  api->RegisterFunction(api, "udp_sendto", (LangNativeFunc)NetUdpSendto, 4);
  api->RegisterFunction(api, "udp_recvfrom", (LangNativeFunc)NetUdpRecvfrom, 1);
  api->RegisterFunction(api, "udp_close", (LangNativeFunc)NetUdpClose, 1);
  api->RegisterFunction(api, "http_get", (LangNativeFunc)NetHttpGet, 1);
  api->RegisterFunction(api, "http_post", (LangNativeFunc)NetHttpPost, 3);
  api->RegisterFunction(api, "http_serve", (LangNativeFunc)NetHttpServe, 3);
  api->RegisterFunction(api, "http_close", (LangNativeFunc)NetHttpClose, 1);

  return 0;
}