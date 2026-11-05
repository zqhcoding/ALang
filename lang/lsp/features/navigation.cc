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

// M3 navigation features: word resolution, identifier occurrences,
// document highlights and the rename range (docs/design/als.md M3).
// Name-based matching over the parsed token stream (skips strings and
// comments); scope-aware resolution lands with the analysis-mode types
// (M5).

#include "lsp/features.h"
#include "lsp/features/feature_utils.h"
#include "lsp/position.h"

#include <string>

namespace lang {
namespace lsp {
namespace features {}  // namespace features

namespace {

bool IsWordCh2(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

}  // namespace

// Defined in lang::lsp: the declarations in features.h live there too.
// `line` arrives in the Span convention (1-based); the LineTable walk is
// 0-based internally.
features::Span WordSpanAt(const frontend::LineTable &lines, int line, int byteCol) {
  if (line < 1 || line > lines.LineCount()) {
    return features::Span{line, byteCol, 0};
  }
  std::string_view text = lines.LineText(line - 1);
  if (byteCol < 0 || byteCol >= static_cast<int>(text.size())) {
    return features::Span{line, byteCol, 0};
  }
  if (!IsWordCh2(text[byteCol])) {
    return features::Span{line, byteCol, 0};
  }
  int s = byteCol;
  while (s > 0 && IsWordCh2(text[s - 1])) {
    s -= 1;
  }
  int e = byteCol;
  while (e < static_cast<int>(text.size()) && IsWordCh2(text[e])) {
    e += 1;
  }
  return features::Span{line, s, e - s};
}

std::vector<features::Span> IdentifierOccurrences(const frontend::ParseOutcome &parse, const std::string &name) {
  std::vector<features::Span> out;
  if (parse.tokens == nullptr) {
    return out;
  }
  for (const auto &tok : *parse.tokens) {
    if (tok.type != lexer::TokenType_Identifier || tok.name != name) {
      continue;
    }
    out.push_back(features::NodeSpan(tok.lineStart, tok.columnStart, tok.columnEnd));
  }
  return out;
}

bool SpanContainsPos(const features::Span &span, int line, int byteCol) {
  return span.line == line && byteCol >= span.col && byteCol < span.col + span.len;
}

features::Span PrepareRenameRange(const DocumentStore::Doc &doc, int line, int byteCol) {
  std::vector<features::SymbolRecord> records;
  CollectSymbolRecords(doc, &records);
  for (const auto &rec : records) {
    if (SpanContainsPos(rec.nameSpan, line, byteCol)) {
      return rec.nameSpan;
    }
  }
  frontend::LineTable lines(doc.text);
  features::Span word = WordSpanAt(lines, line, byteCol);
  // v1 name-based rename: any identifier word is renamable (the rename
  // scope matches the name-based references); scope-aware checks land
  // with the analysis-mode types (M5).
  if (word.len > 0) {
    return word;
  }
  return features::Span{line, byteCol, 0};
}

}  // namespace lsp
}  // namespace lang
