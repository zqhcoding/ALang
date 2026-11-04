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

// textDocument/formatting + rangeFormatting (features/formatting.cc):
// thin adapters over the token formatter (lsp/formatter.{h,cc}) producing
// LSP TextEdit arrays.

#include "lsp/features.h"

#include "lsp/formatter.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

namespace {

using frontend::CharEncoding;
using frontend::LineCharLength;
using frontend::LineTable;
using jsonrpc::AddToObject;
using jsonrpc::GetIntField;
using jsonrpc::GetObjectField;
using jsonrpc::NewArray;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;

cJSON *MakeTextEdit(cJSON *range, const std::string &newText) {
  cJSON *edit = NewObject();
  AddToObject(edit, "range", range);
  AddToObject(edit, "newText", NewString(newText.c_str()));
  cJSON *edits = NewArray();
  jsonrpc::AddToArray(edits, edit);
  return edits;
}

}  // namespace

cJSON *BuildFormattingEdits(const DocumentStore::Doc &doc, CharEncoding enc, std::string *err) {
  std::vector<FormatToken> tokens;
  if (!LexForFormat(doc.text, doc.parse.name(), &tokens, err)) {
    return NewArray();
  }
  const std::string formatted = FormatDocument(doc.text, tokens);
  LineTable lines(doc.text);
  cJSON *range = NewObject();
  cJSON *start = NewObject();
  AddToObject(start, "line", NewInt(0));
  AddToObject(start, "character", NewInt(0));
  cJSON *end = NewObject();
  const int lastLine = lines.LineCount() - 1;
  AddToObject(end, "line", NewInt(lastLine));
  AddToObject(end, "character", NewInt(static_cast<int64_t>(LineCharLength(lines.LineText(lastLine), enc))));
  AddToObject(range, "start", start);
  AddToObject(range, "end", end);
  return MakeTextEdit(range, formatted);
}

cJSON *BuildRangeFormattingEdits(const DocumentStore::Doc &doc, const cJSON *range, CharEncoding enc,
                                 std::string *err) {
  const int64_t startLine = GetIntField(GetObjectField(range, "start"), "line", 0);
  const int64_t startChar = GetIntField(GetObjectField(range, "start"), "character", 0);
  const int64_t endLine = GetIntField(GetObjectField(range, "end"), "line", 0);
  const int64_t endChar = GetIntField(GetObjectField(range, "end"), "character", 0);
  std::vector<FormatToken> tokens;
  if (!LexForFormat(doc.text, doc.parse.name(), &tokens, err)) {
    return NewArray();
  }
  const std::string formatted =
    FormatLineRange(doc.text, tokens, static_cast<int>(startLine) + 1, static_cast<int>(endLine) + 1);
  cJSON *editRange = NewObject();
  cJSON *start = NewObject();
  AddToObject(start, "line", NewInt(startLine));
  AddToObject(start, "character", NewInt(startChar));
  cJSON *end = NewObject();
  AddToObject(end, "line", NewInt(endLine));
  AddToObject(end, "character", NewInt(endChar));
  AddToObject(editRange, "start", start);
  AddToObject(editRange, "end", end);
  return MakeTextEdit(editRange, formatted);
}

}  // namespace lsp
}  // namespace lang
