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

// Position model for the language server (docs/design/als.md sec.5).
//
// The frontend (AST nodes, tokens, diagnostics) addresses columns as 0-based
// BYTE offsets into a line. LSP addresses 0-based "characters" whose unit
// depends on the negotiated positionEncoding: utf-8 (byte columns pass
// through directly) or utf-16 (code units; astral codepoints count 2).
// This module owns the conversion plus the line table, and is the single
// place that knows about CRLF terminators (the '\r' belongs to the
// terminator, never to the line content) and tabs (1 column, by design).

#ifndef __FRONTEND_POSITION_H__
#define __FRONTEND_POSITION_H__

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace lang {
namespace frontend {

enum class CharEncoding {
  Utf8,
  Utf16,
};

// Line table over a document: splits on '\n', strips a trailing '\r' from
// the line content (CRLF), keeps byte offsets of every line start.
class LineTable {
 public:
  explicit LineTable(const std::string &text);

  int LineCount() const { return static_cast<int>(lineStarts_.size()); }

  // 0-based line -> byte offset of its first content byte.
  size_t LineStart(int line) const { return lineStarts_.at(static_cast<size_t>(line)); }

  // Line content without the terminator. Empty for out-of-range lines.
  std::string_view LineText(int line) const;

  // 0-based line containing the byte offset (clamped).
  int LineOfByteOffset(size_t offset) const;

  // Total byte length of the underlying text.
  size_t TextLength() const { return textLen_; }

  const std::vector<size_t> &lineStarts() const { return lineStarts_; }

 private:
  std::vector<size_t> lineStarts_;
  std::vector<size_t> lineContentLens_;  // content length excl. terminator
  const std::string *text_;
  size_t textLen_;
};

// Convert a 0-based byte column into a 0-based character column of the
// requested encoding, walking the line's UTF-8 (single decode source:
// common/utf8.h). Invalid bytes count as one unit each (tolerant, matching
// LSP client practice). byteCol beyond the line clamps to the line length.
size_t ByteColToCharCol(std::string_view line, size_t byteCol, CharEncoding enc);

// Inverse conversion. charCol beyond the line's length clamps.
size_t CharColToByteCol(std::string_view line, size_t charCol, CharEncoding enc);

// Number of encoded units in the whole line (helper for range ends).
size_t LineCharLength(std::string_view line, CharEncoding enc);

}  // namespace frontend
}  // namespace lang

#endif  // __FRONTEND_POSITION_H__
