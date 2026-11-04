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

// textDocument/semanticTokens/full, lexical pass
// (features/semantic_tokens.cc): token classification from the lexer only
// (keyword/operator/comment/string/number). Semantic classification
// ("type" and identifiers) arrives with the M5 analysis pass; the legend
// order is fixed by protocol.h and is part of the wire contract.

#include <algorithm>

#include "lsp/features.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

cJSON *BuildSemanticTokensLexical(const DocumentStore::Doc &doc, frontend::CharEncoding enc) {
  frontend::LineTable lines(doc.text);
  struct Emit {
    int line;
    int64_t charCol;
    int64_t charLen;
    int type;
  };
  std::vector<Emit> emits;
  if (doc.parse.tokens == nullptr) {
    cJSON *out = jsonrpc::NewObject();
    jsonrpc::AddToObject(out, "data", jsonrpc::NewArray());
    return out;
  }
  for (const auto &tok : *doc.parse.tokens) {
    int typeIdx = -1;
    switch (tok.type) {
      case lexer::TokenType_Keyword:
        typeIdx = 0;
        break;
      case lexer::TokenType_Operator:
        typeIdx = 1;
        break;
      case lexer::TokenType_Comment:
        typeIdx = 2;
        break;
      case lexer::TokenType_Literal:
        if (tok.data.lt == LiteralId_str || tok.data.lt == LiteralId_fstr || tok.data.lt == LiteralId_bytes) {
          typeIdx = 3;
        } else {
          typeIdx = 4;
        }
        break;
      default:
        continue;  // identifiers: untyped in the lexical pass
    }
    if (typeIdx < 0 || typeIdx >= protocol::kTokenTypeCount) {
      continue;
    }
    const int lineIdx = tok.lineStart - 1;
    const std::string_view lineText = lines.LineText(lineIdx);
    const int64_t charCol = static_cast<int64_t>(frontend::ByteColToCharCol(lineText, tok.columnStart, enc));
    int spanLen = tok.columnEnd - tok.columnStart;
    if (spanLen < 1) {
      spanLen = 1;
    }
    const int64_t charLen =
      static_cast<int64_t>(frontend::ByteColToCharCol(lineText, tok.columnStart + spanLen, enc)) - charCol;
    if (tok.lineEnd > tok.lineStart) {
      // Multi-line token (block comment / multi-line string): semantic
      // tokens are single-line; emit the first line's slice only.
      const int64_t firstLen =
        static_cast<int64_t>(frontend::ByteColToCharCol(lineText, lineText.size(), enc)) - charCol;
      if (firstLen > 0) {
        emits.push_back(Emit{lineIdx, charCol, firstLen, typeIdx});
      }
      continue;
    }
    if (charLen > 0) {
      emits.push_back(Emit{lineIdx, charCol, charLen, typeIdx});
    }
  }
  // Delta-encode (sorted by position; identical positions stabilized).
  std::sort(emits.begin(), emits.end(), [](const Emit &a, const Emit &b) {
    if (a.line != b.line) {
      return a.line < b.line;
    }
    return a.charCol < b.charCol;
  });
  cJSON *data = jsonrpc::NewArray();
  int prevLine = 0;
  int64_t prevCol = 0;
  for (const auto &e : emits) {
    const int64_t dLine = e.line - prevLine;
    const int64_t dCol = dLine == 0 ? e.charCol - prevCol : e.charCol;
    jsonrpc::AddToArray(data, jsonrpc::NewInt(dLine));
    jsonrpc::AddToArray(data, jsonrpc::NewInt(dCol));
    jsonrpc::AddToArray(data, jsonrpc::NewInt(e.charLen));
    jsonrpc::AddToArray(data, jsonrpc::NewInt(e.type));
    jsonrpc::AddToArray(data, jsonrpc::NewInt(0));  // tokenModifiers
    prevLine = e.line;
    prevCol = e.charCol;
  }
  cJSON *out = jsonrpc::NewObject();
  jsonrpc::AddToObject(out, "data", data);
  return out;
}

}  // namespace lsp
}  // namespace lang
