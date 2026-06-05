/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include "net_context.h"

#include <cstdlib>

NetContext *NetContextNew(void) {
  NetContext *ctx = (NetContext *)calloc(1, sizeof(NetContext));
  return ctx;
}

void NetContextFree(NetContext *ctx) {
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      free((void *)ctx->resultStr);
    }
    if (ctx->peerHost != nullptr) {
      free((void *)ctx->peerHost);
    }
    if (ctx->userData != nullptr) {
      free(ctx->userData);
    }
    free(ctx);
  }
}