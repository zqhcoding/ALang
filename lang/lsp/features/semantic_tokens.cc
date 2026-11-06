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

// textDocument/semanticTokens/full. Two sources merge into one emit list:
// the lexical pass (keyword/operator/comment/string/number, from the token
// stream) and the analysis pass (doc.parse.tokenRecords: type annotation
// names, class/function definition names, call callees -> legend "type" and
// "function"). Rules: a semantic record starting strictly inside a lexical
// token (interpolations inside f-strings) is skipped; a lexical token whose
// start coincides with a semantic record ("void" in a return annotation)
// yields to the semantic classification. The legend order is fixed by
// protocol.h and is part of the wire contract.

#include <algorithm>
#include <set>
#include <tuple>

#include "lsp/features.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

namespace {
struct Emit {
  int line;
  int64_t charCol;
  int64_t charLen;
  int type;
};
}  // namespace

cJSON *BuildSemanticTokensLexical(const DocumentStore::Doc &doc, frontend::CharEncoding enc) {
  frontend::LineTable lines(doc.text);
  std::vector<Emit> emits;
  if (doc.parse.tokens == nullptr) {
    cJSON *out = jsonrpc::NewObject();
    jsonrpc::AddToObject(out, "data", jsonrpc::NewArray());
    return out;
  }
  auto pushToken = [&emits, &lines, enc](int lineIdx, int byteCol, int byteLen, int typeIdx) {
    if (typeIdx < 0 || typeIdx >= protocol::kTokenTypeCount || lineIdx < 0 || lineIdx >= lines.LineCount()) {
      return;
    }
    const std::string_view lineText = lines.LineText(lineIdx);
    const int64_t charCol = static_cast<int64_t>(frontend::ByteColToCharCol(lineText, byteCol, enc));
    if (byteLen < 1) {
      byteLen = 1;
    }
    const int64_t charLen =
      static_cast<int64_t>(frontend::ByteColToCharCol(lineText, byteCol + byteLen, enc)) - charCol;
    if (charLen > 0) {
      emits.push_back(Emit{lineIdx, charCol, charLen, typeIdx});
    }
  };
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
        continue;  // identifiers: classified by the analysis pass
    }
    const int lineIdx = tok.lineStart - 1;
    if (tok.lineEnd > tok.lineStart) {
      // Multi-line token (block comment / multi-line string): semantic
      // tokens are single-line; emit the first line's slice only.
      const std::string_view lineText = lines.LineText(lineIdx);
      const int64_t charCol = static_cast<int64_t>(frontend::ByteColToCharCol(lineText, tok.columnStart, enc));
      const int64_t firstLen =
        static_cast<int64_t>(frontend::ByteColToCharCol(lineText, static_cast<int>(lineText.size()), enc)) - charCol;
      if (firstLen > 0) {
        emits.push_back(Emit{lineIdx, charCol, firstLen, typeIdx});
      }
      continue;
    }
    pushToken(lineIdx, tok.columnStart, tok.columnEnd - tok.columnStart, typeIdx);
  }
  // Semantic records -> legend "type" (5) / "function" (6).
  std::vector<Emit> semantic;
  std::set<std::tuple<int, int64_t, int64_t, int>> seen;
  for (const auto &rec : doc.parse.tokenRecords) {
    const int typeIdx = rec.kind == 1 ? 6 : 5;
    if (rec.line - 1 < 0 || rec.line - 1 >= lines.LineCount()) {
      continue;
    }
    const std::string_view lineText = lines.LineText(rec.line - 1);
    const int64_t charCol = static_cast<int64_t>(frontend::ByteColToCharCol(lineText, rec.colStart, enc));
    int64_t charLen = static_cast<int64_t>(frontend::ByteColToCharCol(lineText, rec.colEnd, enc)) - charCol;
    if (charLen < 1) {
      charLen = 1;
    }
    const auto key = std::make_tuple(rec.line - 1, charCol, charLen, typeIdx);
    if (!seen.insert(key).second) {
      continue;  // one node can be recorded by several compile paths
    }
    semantic.push_back(Emit{rec.line - 1, charCol, charLen, typeIdx});
  }
  // Drop semantic records starting strictly inside a lexical token (call
  // sites inside f-string interpolations stay string-colored).
  std::vector<Emit> merged;
  merged.reserve(emits.size() + semantic.size());
  for (const auto &s : semantic) {
    bool inside = false;
    for (const auto &l : emits) {
      if (l.line == s.line && l.charCol < s.charCol && s.charCol < l.charCol + l.charLen) {
        inside = true;
        break;
      }
    }
    if (!inside) {
      merged.push_back(s);
    }
  }
  // A lexical token whose start coincides with a semantic record yields to
  // the semantic classification ("void" in a return annotation is a type).
  for (const auto &l : emits) {
    bool claimed = false;
    for (const auto &s : semantic) {
      if (s.line == l.line && s.charCol == l.charCol) {
        claimed = true;
        break;
      }
    }
    if (!claimed) {
      merged.push_back(l);
    }
  }
  // Delta-encode (sorted by position; identical positions stabilized).
  std::sort(merged.begin(), merged.end(), [](const Emit &a, const Emit &b) {
    if (a.line != b.line) {
      return a.line < b.line;
    }
    if (a.charCol != b.charCol) {
      return a.charCol < b.charCol;
    }
    // Semantic records sort before lexical ones at the same start so the
    // "yields to semantic" rule holds even for equal-key duplicates.
    return a.type > b.type;
  });
  cJSON *data = jsonrpc::NewArray();
  int prevLine = 0;
  int64_t prevCol = 0;
  for (const auto &e : merged) {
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
