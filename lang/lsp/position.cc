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

#include "lsp/position.h"

#include <algorithm>

#include "common/utf8.h"

namespace lang {
namespace frontend {

LineTable::LineTable(const std::string &text) : text_(&text), textLen_(text.size()) {
  lineStarts_.push_back(0);
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\n') {
      lineStarts_.push_back(i + 1);
    }
  }
  // Content length per line: up to the '\n', minus a trailing '\r'.
  for (size_t li = 0; li < lineStarts_.size(); ++li) {
    const size_t start = lineStarts_[li];
    const size_t next = (li + 1 < lineStarts_.size()) ? lineStarts_[li + 1] : text.size() + 1;
    size_t end = (li + 1 < lineStarts_.size()) ? next - 1 : text.size();
    if (end > start && end <= text.size() && end > 0 && text[end - 1] == '\r') {
      --end;
    }
    lineContentLens_.push_back(end - start);
  }
}

std::string_view LineTable::LineText(int line) const {
  if (line < 0 || static_cast<size_t>(line) >= lineStarts_.size()) {
    return std::string_view();
  }
  const size_t li = static_cast<size_t>(line);
  return std::string_view(text_->data() + lineStarts_[li], lineContentLens_[li]);
}

int LineTable::LineOfByteOffset(size_t offset) const {
  // Upper bound: first line starting after the offset; the answer is the
  // line before it.
  auto it = std::upper_bound(lineStarts_.begin(), lineStarts_.end(), offset);
  return static_cast<int>(it - lineStarts_.begin()) - 1;
}

size_t ByteColToCharCol(std::string_view line, size_t byteCol, CharEncoding enc) {
  if (enc == CharEncoding::Utf8) {
    return byteCol > line.size() ? line.size() : byteCol;
  }
  size_t units = 0;
  size_t i = 0;
  while (i < line.size() && i < byteCol) {
    uint32_t cp = 0;
    int seqLen = 0;
    const size_t maxLen = (line.size() - i < 4) ? (line.size() - i) : 4;
    if (!DecodeUtf8Sequence(line.data() + i, maxLen, &cp, &seqLen)) {
      // Invalid byte: one unit, advance one byte.
      ++i;
      ++units;
      continue;
    }
    if (i + static_cast<size_t>(seqLen) > byteCol) {
      // The target column cuts inside this sequence; the whole sequence
      // still counts as its full unit width for everything before the cut.
      break;
    }
    units += (cp >= 0x10000) ? 2 : 1;
    i += static_cast<size_t>(seqLen);
  }
  return units;
}

size_t CharColToByteCol(std::string_view line, size_t charCol, CharEncoding enc) {
  if (enc == CharEncoding::Utf8) {
    return charCol > line.size() ? line.size() : charCol;
  }
  size_t units = 0;
  size_t i = 0;
  while (i < line.size()) {
    if (units >= charCol) {
      return i;
    }
    uint32_t cp = 0;
    int seqLen = 0;
    const size_t maxLen = (line.size() - i < 4) ? (line.size() - i) : 4;
    if (!DecodeUtf8Sequence(line.data() + i, maxLen, &cp, &seqLen)) {
      ++i;
      ++units;
      continue;
    }
    units += (cp >= 0x10000) ? 2 : 1;
    i += static_cast<size_t>(seqLen);
  }
  return line.size();
}

size_t LineCharLength(std::string_view line, CharEncoding enc) { return ByteColToCharCol(line, line.size(), enc); }

}  // namespace frontend
}  // namespace lang
