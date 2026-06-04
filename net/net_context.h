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
    void *alang_coro;     // HeapFrame* — coroutine that initiated this I/O
    void *alang_api;      // alang_module_api_t* — for CoroResume
    void *user_data;      // Optional user-provided context
    int result_type;      // 0=void, 1=int, 2=float, 3=string, 4=object
    long result_int;
    double result_float;
    const char *result_str;
    void *result_obj;
    int result_port;          // Peer port (for UDP recvfrom)
    const char *peer_host;    // Peer host string (for UDP recvfrom, strdup'd)
} NetContext;

// Create/destroy NetContext
NetContext *NetContextNew(void);
void NetContextFree(NetContext *ctx);

#endif  // __NET_CONTEXT_H__