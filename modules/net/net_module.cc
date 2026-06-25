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
#include "lang_module.h"

#include <hv/hlog.h>
#include <cstdlib>

AL_API int LangModuleInit(LangModuleApi *api) {
#ifdef ENABLE_LIBHV_LOG
  // Enable libhv file logging (libhv.YYYYMMDD.log).
  // Runtime level controlled by AL_NET_LOG env var (numeric):
  //   0=VERBOSE, 1=DEBUG, 2=INFO, 6=SILENT, unset=DISABLED (default)
  hlog_set_file("libhv");
  const char *netLog = getenv("AL_NET_LOG");
  if (netLog != nullptr && netLog[0] != '\0') {
    int level = atoi(netLog);
    hlog_set_level(level);
  } else {
    hlog_disable();
  }
#else
  // Default: suppress libhv log file entirely (file never created)
  hlog_disable();
#endif
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register blocking pump — VM calls this when all coroutines are I/O-waiting
  api->RegisterBlockingPump(api, NetAdapterBlockingPump, nullptr);

  // Register net functions
  api->RegisterFunction(api, "sleep", (LangNativeFunc)NetSleep, 1);
  api->RegisterFunction(api, "dnsResolve", (LangNativeFunc)NetDnsResolve, 1);
  api->RegisterFunction(api, "tcpListen", (LangNativeFunc)NetTcpListen, 3);
  api->RegisterFunction(api, "tcpConnect", (LangNativeFunc)NetTcpConnect, 2);
  api->RegisterFunction(api, "tcpSend", (LangNativeFunc)NetTcpSend, 2);
  api->RegisterFunction(api, "tcpRecv", (LangNativeFunc)NetTcpRecv, 1);
  api->RegisterFunction(api, "tcpClose", (LangNativeFunc)NetTcpClose, 1);
  api->RegisterFunction(api, "udpBind", (LangNativeFunc)NetUdpBind, 2);
  api->RegisterFunction(api, "udpSendto", (LangNativeFunc)NetUdpSendto, 4);
  api->RegisterFunction(api, "udpRecvfrom", (LangNativeFunc)NetUdpRecvfrom, 1);
  api->RegisterFunction(api, "udpClose", (LangNativeFunc)NetUdpClose, 1);
  api->RegisterFunction(api, "httpGet", (LangNativeFunc)NetHttpGet, 1);
  api->RegisterFunction(api, "httpPost", (LangNativeFunc)NetHttpPost, 3);
  api->RegisterFunction(api, "httpServe", (LangNativeFunc)NetHttpServe, 3);
  api->RegisterFunction(api, "httpListenAndServe", (LangNativeFunc)NetHttpListenAndServe, 3);
  api->RegisterFunction(api, "httpClose", (LangNativeFunc)NetHttpClose, 1);

  return 0;
}