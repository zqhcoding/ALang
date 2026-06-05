/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __NET_CONTEXT_H__
#define __NET_CONTEXT_H__

#include <stddef.h>

// Per-connection/per-request state struct.
// Opaque to net_adapter — only net_hv knows the actual handle types.
typedef struct NetContext {
    void *handle;         // libhv handle: hio_t* / htimer_t* / http_client_t* etc.
    void *alangCoro;      // HeapFrame* — coroutine that initiated this I/O
    void *alangApi;       // alang_module_api_t* — for CoroResume
    void *userData;       // Optional user-provided context
    int resultType;       // 0=void, 1=int, 2=float, 3=string, 4=object
    long resultInt;
    double resultFloat;
    const char *resultStr;
    void *resultObj;
    int resultPort;       // Peer port (for UDP recvfrom)
    const char *peerHost; // Peer host string (for UDP recvfrom, strdup'd)
} NetContext;

// Create/destroy NetContext
NetContext *NetContextNew(void);
void NetContextFree(NetContext *ctx);

#endif  // __NET_CONTEXT_H__