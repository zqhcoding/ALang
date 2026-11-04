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

// JSON-RPC 2.0 over LSP stdio framing (docs/design/als.md sec.2).
//
// Content-Length framing per the base protocol: headers terminated by a
// blank line, then exactly N bytes of JSON. The JSON layer is the vendored
// cJSON (modules/json/cjson-src) compiled into als; these helpers wrap it
// with ownership (unique-handle delete) and typed accessors. Malformed
// input (truncated frame, bad JSON, oversized frame) is reported to the
// caller instead of crashing: a server must survive hostile stdin.

#ifndef __LSP_JSONRPC_H__
#define __LSP_JSONRPC_H__

#include <cstdint>
#include <memory>
#include <string>

struct cJSON;

namespace lang {
namespace lsp {
namespace jsonrpc {

// Framing limits: a request bigger than this is rejected (and the
// connection considered unrecoverable -- the stream cannot be resynced
// without a Content-Length boundary).
constexpr size_t kMaxFrameBytes = 64u * 1024 * 1024;

// Owned cJSON tree. The deleter defaults to cJSON_Delete so JsonPtr is
// default-constructible (a null tree).
struct JsonDeleter {
  void operator()(cJSON *tree) const;
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;
JsonPtr ParseJson(const std::string &text, std::string *err);
std::string PrintJson(const cJSON *tree);
JsonPtr DeepClone(const cJSON *tree);

// ---- typed accessors (nullptr/absent safe) ------------------------------
const cJSON *GetObjectField(const cJSON *obj, const char *key);
const char *GetStringField(const cJSON *obj, const char *key, const char *fallback = nullptr);
int64_t GetIntField(const cJSON *obj, const char *key, int64_t fallback = 0);
bool GetBoolField(const cJSON *obj, const char *key, bool fallback = false);

// Builders: start/null-terminated varargs of (const char* key, const cJSON*
// value | JsonPtr rvalue) pairs, terminated by a nullptr key.
cJSON *NewObject();
cJSON *NewArray();
cJSON *NewString(const char *value);
cJSON *NewInt(int64_t value);
cJSON *NewBool(bool value);
void AddToObject(cJSON *obj, const char *key, cJSON *value);
void AddToArray(cJSON *arr, cJSON *value);

// One incoming message: request (has id), notification, or response.
struct Message {
  bool isValid = false;
  bool hasId = false;
  int64_t id = 0;
  std::string method;  // empty for responses
  JsonPtr params;      // may be null
  JsonPtr result;      // responses only
};

// Blocking framed read from `fd`. Returns false on EOF or unrecoverable
// framing error (`err` describes the failure; the caller should exit).
bool ReadMessage(int fd, Message *out, std::string *err);

// Serialize and write one frame to `fd`. Returns false on write failure.
bool WriteJson(int fd, const cJSON *tree);
bool WriteText(int fd, const std::string &jsonText);

// Build an outgoing request/notification body.
std::string MakeResponseText(int64_t id, const cJSON *result);
std::string MakeErrorResponseText(int64_t id, int code, const std::string &message);
std::string MakeNotificationText(const std::string &method, const cJSON *params);

}  // namespace jsonrpc
}  // namespace lsp
}  // namespace lang

#endif  // __LSP_JSONRPC_H__
