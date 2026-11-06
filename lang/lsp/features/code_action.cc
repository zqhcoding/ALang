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

// textDocument/codeAction: type-annotation insertion for unannotated
// variables. The analysis pass records every unannotated name-target
// initializer with its compiler-inferred type (the same engine as
// inlayHint), so a cursor resting on such a target offers one refactor
// action that inserts ": <type>" right after the name. The edit is a
// plain WorkspaceEdit under changes[uri]; annotated targets (never in
// analysisTypes) yield no action. Positions leave in the negotiated
// encoding.

#include <string>

#include "lsp/features.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

cJSON *BuildCodeActions(const DocumentStore::Doc &doc, const std::string &uri, int line, int byteCol,
                        frontend::CharEncoding enc) {
  cJSON *arr = jsonrpc::NewArray();
  if (line < 1 || byteCol < 0) {
    return arr;
  }
  const frontend::LineTable lines(doc.text);
  const int lineIdx = line - 1;
  if (lineIdx >= lines.LineCount()) {
    return arr;
  }
  const std::string_view lineText = lines.LineText(lineIdx);
  for (const auto &at : doc.parse.analysisTypes) {
    if (at.line != line || byteCol < at.colStart || byteCol >= at.colEnd) {
      continue;
    }
    // The target name text (identifiers are ASCII word characters, so the
    // byte slice is the name).
    int end = at.colEnd;
    if (end > static_cast<int>(lineText.size())) {
      end = static_cast<int>(lineText.size());
    }
    std::string name(lineText.substr(at.colStart, end - at.colStart > 0 ? end - at.colStart : 0));
    const int64_t charStart = static_cast<int64_t>(frontend::ByteColToCharCol(lineText, at.colEnd, enc));
    cJSON *pos = jsonrpc::NewObject();
    jsonrpc::AddToObject(pos, "line", jsonrpc::NewInt(lineIdx));
    jsonrpc::AddToObject(pos, "character", jsonrpc::NewInt(charStart));
    cJSON *range = jsonrpc::NewObject();
    jsonrpc::AddToObject(range, "start", pos);
    cJSON *endPos = jsonrpc::NewObject();
    jsonrpc::AddToObject(endPos, "line", jsonrpc::NewInt(lineIdx));
    jsonrpc::AddToObject(endPos, "character", jsonrpc::NewInt(charStart));
    jsonrpc::AddToObject(range, "end", endPos);
    cJSON *edit = jsonrpc::NewObject();
    jsonrpc::AddToObject(edit, "range", range);
    jsonrpc::AddToObject(edit, "newText", jsonrpc::NewString((": " + at.type).c_str()));
    cJSON *edits = jsonrpc::NewArray();
    jsonrpc::AddToArray(edits, edit);
    cJSON *changes = jsonrpc::NewObject();
    jsonrpc::AddToObject(changes, uri.c_str(), edits);
    cJSON *wkspEdit = jsonrpc::NewObject();
    jsonrpc::AddToObject(wkspEdit, "changes", changes);
    cJSON *action = jsonrpc::NewObject();
    jsonrpc::AddToObject(action, "title", jsonrpc::NewString(("Annotate '" + name + "' as '" + at.type + "'").c_str()));
    jsonrpc::AddToObject(action, "kind", jsonrpc::NewString("refactor"));
    jsonrpc::AddToObject(action, "diagnostics", jsonrpc::NewArray());
    jsonrpc::AddToObject(action, "edit", wkspEdit);
    jsonrpc::AddToArray(arr, action);
  }
  return arr;
}

}  // namespace lsp
}  // namespace lang
