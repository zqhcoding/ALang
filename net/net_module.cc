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
#include "../lang/api/alang_module.h"

#include <hv/hlog.h>

DA_API int alang_module_init(alang_module_api_t *api) {
#ifndef ENABLE_LIBHV_LOG
  // Suppress libhv default file logger (creates libhv.YYYYMMDD.log in CWD)
  hlog_disable();
#endif
  if (api->version != ALANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register blocking pump — VM calls this when all coroutines are I/O-waiting
  api->RegisterBlockingPump(api, NetAdapterBlockingPump, nullptr);

  // Register net functions
  api->RegisterFunction(api, "sleep", (alang_native_func_t)NetSleep, 1);
  api->RegisterFunction(api, "dns_resolve", (alang_native_func_t)NetDnsResolve, 1);
  api->RegisterFunction(api, "tcp_listen", (alang_native_func_t)NetTcpListen, 3);
  api->RegisterFunction(api, "tcp_connect", (alang_native_func_t)NetTcpConnect, 2);
  api->RegisterFunction(api, "tcp_send", (alang_native_func_t)NetTcpSend, 2);
  api->RegisterFunction(api, "tcp_recv", (alang_native_func_t)NetTcpRecv, 1);
  api->RegisterFunction(api, "tcp_close", (alang_native_func_t)NetTcpClose, 1);
  api->RegisterFunction(api, "udp_bind", (alang_native_func_t)NetUdpBind, 2);
  api->RegisterFunction(api, "udp_sendto", (alang_native_func_t)NetUdpSendto, 4);
  api->RegisterFunction(api, "udp_recvfrom", (alang_native_func_t)NetUdpRecvfrom, 1);
  api->RegisterFunction(api, "udp_close", (alang_native_func_t)NetUdpClose, 1);
  api->RegisterFunction(api, "http_get", (alang_native_func_t)NetHttpGet, 1);
  api->RegisterFunction(api, "http_post", (alang_native_func_t)NetHttpPost, 3);
  api->RegisterFunction(api, "http_serve", (alang_native_func_t)NetHttpServe, 3);
  api->RegisterFunction(api, "http_close", (alang_native_func_t)NetHttpClose, 1);

  return 0;
}