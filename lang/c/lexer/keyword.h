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

#ifndef __LEXER_KEYWORD_H__
#define __LEXER_KEYWORD_H__

namespace lang {
namespace lexer {
#define VA_NARGS(...) VA_NARGS_(__VA_ARGS__, 5, 4, 3, 2, 1)
#define VA_NARGS_(_1, _2, _3, _4, _5, N, ...) N
#define KEYWORD_DISPATCH_(N, ...) KEYWORD_##N(__VA_ARGS__)
#define KEYWORD_DISPATCH(N, ...) KEYWORD_DISPATCH_(N, __VA_ARGS__)
#define KEYWORD_1(K) KwId_##K,
#define KEYWORD_2(K, A1) KwId_##K,
#define KEYWORD_3(K, A1, A2) KwId_##K,
#define KEYWORD_4(K, A1, A2, A3) KwId_##K,
#define KEYWORD_5(K, A1, A2, A3, A4) KwId_##K,
#define KEYWORD(...) KEYWORD_DISPATCH(VA_NARGS(__VA_ARGS__), __VA_ARGS__)
typedef enum KeywordId {
#include "keyword.list"
  KwId_End
} KwId;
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

typedef struct NameToKeywordId {
  const char *name;
  KwId id;
} NameToKwId;

const char *ToStr(KwId kwid);
}  // namespace lexer
}  // namespace lang
#endif  // __LEXER_KEYWORD_H__