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

// textDocument/inlayHint (features/inlay.cc): the initializer types the
// analysis pass recorded during compilation (Compiler inference -- the
// same engine the annotation checks use). Each hint renders in the gap
// right after the target name (attach column = the name's exclusive
// end), so "x = 4.5" shows ": float" between the name and the "=".
// Positions leave in the negotiated encoding.

#include <string>

#include "lsp/features.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

cJSON *BuildInlayHints(const DocumentStore::Doc &doc, frontend::CharEncoding enc) {
  const frontend::LineTable lines(doc.text);
  cJSON *arr = jsonrpc::NewArray();
  for (const auto &at : doc.parse.analysisTypes) {
    const int line0 = at.line - 1;
    if (line0 < 0 || line0 >= lines.LineCount()) {
      continue;
    }
    cJSON *pos = jsonrpc::NewObject();
    jsonrpc::AddToObject(pos, "line", jsonrpc::NewInt(line0));
    jsonrpc::AddToObject(
      pos, "character", jsonrpc::NewInt(static_cast<int64_t>(ByteColToCharCol(lines.LineText(line0), at.colEnd, enc))));
    cJSON *hint = jsonrpc::NewObject();
    jsonrpc::AddToObject(hint, "position", pos);
    jsonrpc::AddToObject(hint, "label", jsonrpc::NewString((": " + at.type).c_str()));
    // CompletionItemKind-style InlayHintKind: 1 = Type.
    jsonrpc::AddToObject(hint, "kind", jsonrpc::NewInt(1));
    jsonrpc::AddToArray(arr, hint);
  }
  return arr;
}

}  // namespace lsp
}  // namespace lang
