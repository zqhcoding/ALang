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

#include "lsp/jsonrpc.h"

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "cJSON.h"
#include "common/common.h"

#ifdef _WIN32
#include <io.h>
#define ALS_READ(fd, buf, n) ::_read(fd, buf, static_cast<unsigned int>(n))
#define ALS_WRITE(fd, buf, n) ::_write(fd, buf, static_cast<unsigned int>(n))
typedef int ssize_t_compat;
#else
#include <unistd.h>
#define ALS_READ(fd, buf, n) ::read(fd, buf, n)
#define ALS_WRITE(fd, buf, n) ::write(fd, buf, n)
#endif

namespace lang {
namespace lsp {
namespace jsonrpc {

namespace {
// Portable ssize_t-shaped raw IO (retry on EINTR).
long RawRead(int fd, char *buf, size_t n) {
  for (EVER) {
    const auto r = ALS_READ(fd, buf, n);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    return static_cast<long>(r);
  }
}

long RawWrite(int fd, const char *buf, size_t n) {
  for (EVER) {
    const auto w = ALS_WRITE(fd, buf, n);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    return static_cast<long>(w);
  }
}
}  // namespace

void JsonDeleter::operator()(cJSON *tree) const { cJSON_Delete(tree); }

JsonPtr ParseJson(const std::string &text, std::string *err) {
  cJSON *tree = cJSON_Parse(text.c_str());
  if (tree == nullptr) {
    if (err != nullptr) {
      const char *ep = cJSON_GetErrorPtr();
      *err = std::string("invalid JSON");
      if (ep != nullptr) {
        *err += std::string(" near: ") + ep;
      }
    }
    return JsonPtr(nullptr);
  }
  return JsonPtr(tree);
}

std::string PrintJson(const cJSON *tree) {
  char *printed = cJSON_PrintUnformatted(tree);
  if (printed == nullptr) {
    return "{}";
  }
  std::string out(printed);
  cJSON_free(printed);
  return out;
}

JsonPtr DeepClone(const cJSON *tree) {
  if (tree == nullptr) {
    return JsonPtr(nullptr);
  }
  return JsonPtr(cJSON_Duplicate(tree, 1));
}

const cJSON *GetObjectField(const cJSON *obj, const char *key) {
  if (obj == nullptr || !cJSON_IsObject(obj)) {
    return nullptr;
  }
  return cJSON_GetObjectItemCaseSensitive(obj, key);
}

const char *GetStringField(const cJSON *obj, const char *key, const char *fallback) {
  const cJSON *field = GetObjectField(obj, key);
  if (field == nullptr || !cJSON_IsString(field)) {
    return fallback;
  }
  return field->valuestring;
}

int64_t GetIntField(const cJSON *obj, const char *key, int64_t fallback) {
  const cJSON *field = GetObjectField(obj, key);
  if (field == nullptr || !cJSON_IsNumber(field)) {
    return fallback;
  }
  return static_cast<int64_t>(field->valuedouble);
}

bool GetBoolField(const cJSON *obj, const char *key, bool fallback) {
  const cJSON *field = GetObjectField(obj, key);
  if (field == nullptr || !cJSON_IsBool(field)) {
    return fallback;
  }
  return cJSON_IsTrue(field);
}

cJSON *NewObject() { return cJSON_CreateObject(); }
cJSON *NewArray() { return cJSON_CreateArray(); }
cJSON *NewString(const char *value) { return cJSON_CreateString(value); }
cJSON *NewInt(int64_t value) { return cJSON_CreateNumber(static_cast<double>(value)); }
cJSON *NewBool(bool value) { return cJSON_CreateBool(value ? 1 : 0); }

void AddToObject(cJSON *obj, const char *key, cJSON *value) {
  if (obj == nullptr || key == nullptr || value == nullptr) {
    if (value != nullptr) {
      cJSON_Delete(value);
    }
    return;
  }
  cJSON_AddItemToObject(obj, key, value);
}

void AddToArray(cJSON *arr, cJSON *value) {
  if (arr == nullptr || value == nullptr) {
    if (value != nullptr) {
      cJSON_Delete(value);
    }
    return;
  }
  cJSON_AddItemToArray(arr, value);
}

namespace {

// Read exactly n bytes from fd. Returns false on EOF mid-read or IO error.
bool ReadExact(int fd, char *buf, size_t n) {
  size_t got = 0;
  while (got < n) {
    const long r = RawRead(fd, buf + got, n - got);
    if (r == 0) {
      return false;  // EOF
    }
    if (r < 0) {
      return false;
    }
    got += static_cast<size_t>(r);
  }
  return true;
}

bool WriteAll(int fd, const char *buf, size_t n) {
  size_t put = 0;
  while (put < n) {
    const long w = RawWrite(fd, buf + put, n - put);
    if (w < 0) {
      return false;
    }
    put += static_cast<size_t>(w);
  }
  return true;
}

// Parse the header block: lines until an empty line. Returns the declared
// Content-Length, or -1 when absent. Case-insensitive header names; both
// \r\n and \n line endings are accepted.
bool ParseHeaders(const std::string &block, size_t *contentLength, std::string *err) {
  *contentLength = 0;
  bool haveLength = false;
  size_t pos = 0;
  while (pos < block.size()) {
    size_t eol = block.find('\n', pos);
    if (eol == std::string::npos) {
      *err = "header block not terminated";
      return false;
    }
    std::string line = block.substr(pos, eol - pos);
    pos = eol + 1;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      break;  // end of headers
    }
    const size_t colon = line.find(':');
    if (colon == std::string::npos) {
      continue;  // tolerate unknown header syntax
    }
    std::string name = line.substr(0, colon);
    for (auto &c : name) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    size_t vstart = colon + 1;
    while (vstart < line.size() && (line[vstart] == ' ' || line[vstart] == '\t')) {
      ++vstart;
    }
    std::string value = line.substr(vstart);
    if (name == "content-length") {
      char *end = nullptr;
      const unsigned long long len = std::strtoull(value.c_str(), &end, 10);
      if (end == value.c_str()) {
        *err = "invalid Content-Length";
        return false;
      }
      *contentLength = static_cast<size_t>(len);
      haveLength = true;
    }
  }
  if (!haveLength) {
    *err = "missing Content-Length header";
    return false;
  }
  return true;
}

}  // namespace

bool ReadMessage(int fd, Message *out, std::string *err) {
  // Read header block byte-wise until the blank line (headers are small;
  // byte-wise reads cannot desync the stream).
  std::string block;
  block.reserve(256);
  for (EVER) {
    char c = 0;
    const long r = RawRead(fd, &c, 1);
    if (r == 0) {
      return false;  // clean EOF
    }
    if (r < 0) {
      *err = "read error on stdin";
      return false;
    }
    block.push_back(c);
    // End of headers: a blank line. Accept both CRLF (\r\n\r\n) and
    // bare-LF (\n\n) terminators.
    const size_t n = block.size();
    if (n >= 4 && block[n - 4] == '\r' && block[n - 3] == '\n' && block[n - 2] == '\r' && block[n - 1] == '\n') {
      break;
    }
    if (n >= 2 && block[n - 2] == '\n' && block[n - 1] == '\n') {
      break;
    }
    if (block.size() > 64 * 1024) {
      *err = "header block too large";
      return false;
    }
  }
  size_t contentLength = 0;
  if (!ParseHeaders(block, &contentLength, err)) {
    return false;
  }
  if (contentLength > kMaxFrameBytes) {
    *err = "frame exceeds size limit";
    return false;
  }
  std::string body(contentLength, '\0');
  if (contentLength > 0 && !ReadExact(fd, &body[0], contentLength)) {
    *err = "truncated frame body";
    return false;
  }
  JsonPtr tree = ParseJson(body, err);
  if (tree == nullptr) {
    return false;
  }
  if (!cJSON_IsObject(tree.get())) {
    *err = "message is not a JSON object";
    return false;
  }
  const cJSON *idField = GetObjectField(tree.get(), "id");
  if (idField != nullptr && (cJSON_IsNumber(idField) || cJSON_IsString(idField))) {
    out->hasId = true;
    if (cJSON_IsNumber(idField)) {
      out->id = static_cast<int64_t>(idField->valuedouble);
    }
  }
  const char *method = GetStringField(tree.get(), "method");
  if (method != nullptr) {
    out->method = method;
  }
  const cJSON *params = GetObjectField(tree.get(), "params");
  if (params != nullptr) {
    out->params = DeepClone(params);
  }
  const cJSON *result = GetObjectField(tree.get(), "result");
  if (result != nullptr) {
    out->result = DeepClone(result);
  }
  out->isValid = true;
  return true;
}

std::string MakeResponseText(int64_t id, const cJSON *result) {
  cJSON *root = NewObject();
  cJSON_AddStringToObject(root, "jsonrpc", "2.0");
  cJSON_AddNumberToObject(root, "id", static_cast<double>(id));
  cJSON_AddItemToObject(root, "result", result != nullptr ? cJSON_Duplicate(result, 1) : cJSON_CreateNull());
  std::string out = PrintJson(root);
  cJSON_Delete(root);
  return out;
}

std::string MakeErrorResponseText(int64_t id, int code, const std::string &message) {
  cJSON *root = NewObject();
  cJSON_AddStringToObject(root, "jsonrpc", "2.0");
  cJSON_AddNumberToObject(root, "id", static_cast<double>(id));
  cJSON *errObj = NewObject();
  cJSON_AddNumberToObject(errObj, "code", code);
  cJSON_AddStringToObject(errObj, "message", message.c_str());
  cJSON_AddItemToObject(root, "error", errObj);
  std::string out = PrintJson(root);
  cJSON_Delete(root);
  return out;
}

std::string MakeNotificationText(const std::string &method, const cJSON *params) {
  cJSON *root = NewObject();
  cJSON_AddStringToObject(root, "jsonrpc", "2.0");
  cJSON_AddStringToObject(root, "method", method.c_str());
  if (params != nullptr) {
    cJSON_AddItemToObject(root, "params", cJSON_Duplicate(params, 1));
  }
  std::string out = PrintJson(root);
  cJSON_Delete(root);
  return out;
}

bool WriteText(int fd, const std::string &jsonText) {
  std::string frame = "Content-Length: " + std::to_string(jsonText.size()) + "\r\n\r\n" + jsonText;
  return WriteAll(fd, frame.data(), frame.size());
}

bool WriteJson(int fd, const cJSON *tree) {
  if (tree == nullptr) {
    return WriteText(fd, "{}");
  }
  return WriteText(fd, PrintJson(tree));
}

}  // namespace jsonrpc
}  // namespace lsp
}  // namespace lang
