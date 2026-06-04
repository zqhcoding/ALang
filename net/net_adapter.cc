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
#include "net_hv.h"

#include <cstdlib>

// Blocking pump — called by VM when all coroutines are I/O-waiting
void NetAdapterBlockingPump(void *ctx) {
  void *loop = NetHvGetLoop();
  NetHvBlockingPump(loop);
}

// Resume coroutine — called by libhv callbacks when I/O completes
void NetAdapterResumeCoro(void *api, void *hf, void *io_context) {
  auto *alangApi = static_cast<alang_module_api_t *>(api);
  alangApi->CoroResume(alangApi, hf, io_context);
}

// Timer/sleep — stub, will implement in 3.5
alang_slot_t NetSleep(alang_module_api_t *api, alang_slot_t *args, int argc) {
  api->MakeVoid();
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// DNS — stub, will implement in 3.6
alang_slot_t NetDnsResolve(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_STRING;
  result.value.str_val = "";
  return result;
}

// TCP stubs — will implement in 3.7
alang_slot_t NetTcpListen(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpConnect(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpSend(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpRecv(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetTcpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// UDP stubs — will implement in 3.8
alang_slot_t NetUdpBind(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetUdpSendto(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetUdpRecvfrom(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetUdpClose(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// HTTP client stubs — will implement in 3.9
alang_slot_t NetHttpGet(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

alang_slot_t NetHttpPost(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}

// HTTP server stub — will implement in 3.10
alang_slot_t NetHttpServe(alang_module_api_t *api, alang_slot_t *args, int argc) {
  alang_slot_t result;
  result.type = ALANG_SLOT_VOID;
  return result;
}