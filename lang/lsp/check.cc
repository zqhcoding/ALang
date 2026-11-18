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

#include "lsp/check.h"

#include <cstdio>

#include "cJSON.h"
#include "lsp/frontend.h"
#include "lsp/jsonrpc.h"

namespace lang {
namespace lsp {

int RunCheck(const std::string &path, bool semantic, bool strict) {
  frontend::ParseOptions options;
  options.recovery = true;
  options.semantic = semantic;
  options.strict = strict;
  frontend::ParseOutcome outcome = frontend::ParseFile(path, options);

  cJSON *arr = jsonrpc::NewArray();
  for (const auto &d : outcome.sink.diags()) {
    cJSON *item = jsonrpc::NewObject();
    jsonrpc::AddToObject(item, "file", jsonrpc::NewString(d.filename.c_str()));
    jsonrpc::AddToObject(item, "line", jsonrpc::NewInt(d.line));
    jsonrpc::AddToObject(item, "col", jsonrpc::NewInt(d.col + 1));
    jsonrpc::AddToObject(item, "len", jsonrpc::NewInt(d.colLen));
    jsonrpc::AddToObject(item, "severity",
                         jsonrpc::NewString(d.severity == frontend::DiagSeverity::Warning ? "warning" : "error"));
    jsonrpc::AddToObject(item, "message", jsonrpc::NewString(d.message.c_str()));
    if (!d.code.empty()) {
      jsonrpc::AddToObject(item, "code", jsonrpc::NewString(d.code.c_str()));
    }
    jsonrpc::AddToArray(arr, item);
  }
  if (outcome.sink.truncated()) {
    cJSON *item = jsonrpc::NewObject();
    jsonrpc::AddToObject(item, "file", jsonrpc::NewString(path.c_str()));
    jsonrpc::AddToObject(item, "line", jsonrpc::NewInt(0));
    jsonrpc::AddToObject(item, "col", jsonrpc::NewInt(0));
    jsonrpc::AddToObject(item, "len", jsonrpc::NewInt(1));
    jsonrpc::AddToObject(item, "severity", jsonrpc::NewString("warning"));
    jsonrpc::AddToObject(item, "message",
                         jsonrpc::NewString("diagnostics truncated (more than 50 defects in this file)"));
    jsonrpc::AddToArray(arr, item);
  }
  const std::string text = jsonrpc::PrintJson(arr);
  cJSON_Delete(arr);
  outcome.Close();

  std::fputs(text.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  return outcome.HasErrors() ? 1 : 0;
}

}  // namespace lsp
}  // namespace lang
