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

// Comment-preserving token formatter (docs/design/als.md formatting rules):
//   - 4-space indentation, `{` stays on its header line
//   - one space around binary operators, after `,`
//   - slice colons stay compact (`a[1:2]`); other colons are spaced
//     (annotations `x : int`, ternary `a ? b : c`, dict entries)
//   - comments and blank lines are preserved; long lines are never
//     re-wrapped; string literals are re-emitted as their ORIGINAL source
//     slices (no quote normalization, no escape re-encoding)
//   - a block whose `{` and inner content sit on one source line stays
//     single-line; multi-line blocks put `}` on its own line
// The output of Format on its own output is byte-identical (idempotency is
// a red line, pinned by tests).

#ifndef __LSP_FORMATTER_H__
#define __LSP_FORMATTER_H__

#include <string>
#include <utility>
#include <vector>

#include "lexer/lexer.h"

namespace lang {
namespace lsp {

// Token stream with source slices attached (token.name is post-processed
// for literals -- unescaped -- so the formatter always re-slices the
// original text). Built by LexForFormat, which keeps f-strings raw (the
// expansion tokens would not map 1:1 onto the source).
struct FormatToken {
  lexer::Token token;
  std::string text;  // exact source slice
};

// Lex `text` for formatting. Returns false when the lexer reports an error
// (the caller declines to format broken input).
bool LexForFormat(const std::string &text, const std::string &name, std::vector<FormatToken> *out, std::string *err);

// Format the whole document.
std::string FormatDocument(const std::string &text, const std::vector<FormatToken> &tokens);

// Format only the tokens on [startLine, endLine] (1-based, inclusive);
// indentation context is computed from the full stream. Returns the
// replacement text for those lines.
std::string FormatLineRange(const std::string &text, const std::vector<FormatToken> &tokens, int startLine,
                            int endLine);

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_FORMATTER_H__
