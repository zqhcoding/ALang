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

#ifndef __LEXER_IDENTIFIER_H__
#define __LEXER_IDENTIFIER_H__

#include "common/utf8.h"
#include "common/xid_tables.h"

namespace lang {
namespace lexer {
// Identifier name like c/cpp.
//
// ASCII identifiers follow [a-zA-Z_][a-zA-Z0-9_]* (byte fast path). Non-ASCII
// identifiers decode strict RFC 3629 UTF-8 sequences and accept codepoints in
// Unicode XID_Start (first char) / XID_Continue (continuations) -- the same
// classes Python/Java/Rust use. Invisible format characters (zero-width,
// bidi controls) and symbols/emoji are NOT identifier characters and fall
// through to the lexer's "unrecognized character" error.
// `start` must be NUL-terminated (lexer lines always are); the decoder never
// reads past a NUL because 0x00 is not a continuation byte.
static inline int MatchName(const char *start) {
  int pos = 0;
  char c = start[pos];
  if (c == '\0') {
    return 0;
  }
  // Starts with [a-z][A-Z]_ or Unicode XID_Start
  if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
    ++pos;
  } else if (static_cast<unsigned char>(c) >= 0x80) {
    uint32_t cp;
    int seqLen;
    if (!DecodeUtf8Sequence(start, 4, &cp, &seqLen) || !IsXidStart(cp)) {
      return 0;
    }
    pos += seqLen;
  } else {
    return 0;
  }
  // Follow with [a-z][A-Z][0-9]_ or Unicode XID_Continue
  while (start[pos] != '\0') {
    c = start[pos];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') {
      ++pos;
      continue;
    }
    if (static_cast<unsigned char>(c) >= 0x80) {
      uint32_t cp;
      int seqLen;
      if (!DecodeUtf8Sequence(start + pos, 4, &cp, &seqLen) || !IsXidContinue(cp)) {
        return pos;
      }
      pos += seqLen;
      continue;
    }
    return pos;
  }
  return pos;
}
}  // namespace lexer
}  // namespace lang

#endif  // __LEXER_IDENTIFIER_H__
