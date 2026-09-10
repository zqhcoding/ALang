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

#include "common/common.h"
#include "common/utf8.h"
#include "common/xid_tables.h"
#include "token.h"

namespace lang {
namespace lexer {
#define TO_STR(s) #s
#define VA_NARGS(...) VA_NARGS_(__VA_ARGS__, 5, 4, 3, 2, 1)
#define VA_NARGS_(_1, _2, _3, _4, _5, N, ...) N
#define KEYWORD_DISPATCH_(N, ...) KEYWORD_##N(__VA_ARGS__)
#define KEYWORD_DISPATCH(N, ...) KEYWORD_DISPATCH_(N, __VA_ARGS__)
#define KEYWORD_1(K) {TO_STR(K), KwId_##K},
#define KEYWORD_2(K, A1) {TO_STR(K), KwId_##K}, {TO_STR(A1), KwId_##K},
#define KEYWORD_3(K, A1, A2) {TO_STR(K), KwId_##K}, {TO_STR(A1), KwId_##K}, {TO_STR(A2), KwId_##K},
#define KEYWORD_4(K, A1, A2, A3) \
  {TO_STR(K), KwId_##K}, {TO_STR(A1), KwId_##K}, {TO_STR(A2), KwId_##K}, {TO_STR(A3), KwId_##K},
#define KEYWORD_5(K, A1, A2, A3, A4) \
  {TO_STR(K), KwId_##K}, {TO_STR(A1), KwId_##K}, {TO_STR(A2), KwId_##K}, {TO_STR(A3), KwId_##K}, {TO_STR(A4), KwId_##K},
#define KEYWORD(...) KEYWORD_DISPATCH(VA_NARGS(__VA_ARGS__), __VA_ARGS__)
NameToKwId _keywords[]{
#include "keyword.list"
};
#undef KEYWORD
#undef KEYWORD_1
#undef KEYWORD_2
#undef KEYWORD_3
#undef KEYWORD_4
#undef KEYWORD_5
#undef KEYWORD_DISPATCH
#undef KEYWORD_DISPATCH_
#undef VA_NARGS
#undef VA_NARGS_

Token TraverseKwTable(const char *start) {
  auto pos = FindNameIndex<NameToKwId>(start, _keywords, sizeof(_keywords) / sizeof(NameToKwId));
  if (pos != -1) {
    const auto &kw = _keywords[pos];
    size_t kwLen = strlen(kw.name);

    // For keyword-based tokens, ensure the next character is not an
    // identifier character. This prevents matching "do" as prefix of
    // "doubled", "do_file", etc. Non-ASCII continuations count as identifier
    // characters only when they decode to a valid XID_Continue codepoint
    // (so "ifπ" is the identifier "ifπ", while "if©" leaves "if" a
    // keyword and errors on the offending character).
    if (kw.name[0] >= 'a' && kw.name[0] <= 'z') {
      // Keyword - check that next char is not an identifier character
      char nextChar = start[kwLen];
      bool nextIsIdent = (nextChar >= 'a' && nextChar <= 'z') || (nextChar >= 'A' && nextChar <= 'Z') ||
                         (nextChar >= '0' && nextChar <= '9') || nextChar == '_';
      if (!nextIsIdent && static_cast<unsigned char>(nextChar) >= 0x80) {
        uint32_t cp;
        int seqLen;
        nextIsIdent = DecodeUtf8Sequence(start + kwLen, 4, &cp, &seqLen) && IsXidContinue(cp);
      }
      if (nextIsIdent) {
        // This is part of an identifier, not a keyword
        return Token{.type = TokenType_End};
      }
    }

    auto t = Token{.type = TokenType_Keyword};
    t.data.kw = kw.id;
    t.start = start;
    t.len = kwLen;
    t.name.assign(kw.name, kwLen);
    return t;
  }
  return Token{.type = TokenType_End};
}

#define VA_NARGS(...) VA_NARGS_(__VA_ARGS__, 5, 4, 3, 2, 1)
#define VA_NARGS_(_1, _2, _3, _4, _5, N, ...) N
#define KEYWORD_DISPATCH_(N, ...) KEYWORD_##N(__VA_ARGS__)
#define KEYWORD_DISPATCH(N, ...) KEYWORD_DISPATCH_(N, __VA_ARGS__)
#define KEYWORD_1(K) #K,
#define KEYWORD_2(K, A1) #K "/" #A1 "[alias]",
#define KEYWORD_3(K, A1, A2) #K "/" #A1 "[alias]/" #A2 "[alias]",
#define KEYWORD_4(K, A1, A2, A3) #K "/" #A1 "[alias]/" #A2 "[alias]/" #A3 "[alias]",
#define KEYWORD_5(K, A1, A2, A3, A4) #K "/" #A1 "[alias]/" #A2 "[alias]/" #A3 "[alias]/" #A4 "[alias]",
#define KEYWORD(...) KEYWORD_DISPATCH(VA_NARGS(__VA_ARGS__), __VA_ARGS__)
const char *_keywordsStr[] = {
#include "keyword.list"
  "End",
};
#undef KEYWORD
#undef KEYWORD_1
#undef KEYWORD_2
#undef KEYWORD_3
#undef KEYWORD_4
#undef KEYWORD_5
#undef KEYWORD_DISPATCH
#undef KEYWORD_DISPATCH_
#undef VA_NARGS
#undef VA_NARGS_

const char *ToStr(KwId kwid) {
  if (kwid < 0 || kwid >= KwId_End) {
    return "<invalid>";
  }
  return _keywordsStr[kwid];
}
}  // namespace lexer
}  // namespace lang