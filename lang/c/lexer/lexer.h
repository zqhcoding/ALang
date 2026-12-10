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

#ifndef __LEXER_LEXER_H__
#define __LEXER_LEXER_H__

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "token.h"

namespace lang {
namespace lexer {
#define MAX_LINE_SIZE 4096

class Lexer {
 public:
  explicit Lexer(const std::string &filename);
  explicit Lexer(const char *sourceLines, const std::string &name = "<code-string>");
  ~Lexer();

  const Token NextToken();
  const std::vector<Token> &Tokens();

  void Dump();

  const std::string &filename() const { return filename_; }

  bool supportIndent() const { return supportIndent_; }

  // Keep f-string tokens whole (no expansion into text/expr token runs).
  // The formatter re-emits ORIGINAL source slices; the synthetic expansion
  // tokens do not map 1:1 onto the source, so it lexes with this on. The
  // parser keeps the default (expansion).
  void SetKeepFStringRaw(bool keep) { keepFStringRaw_ = keep; }

 private:
  void OpenFile(const std::string &filename);
  void ReadLine();
  const Token TokenInLine();
  bool IsLineEnd() const;
  void SetLineInfo(TokenPtr token);

  Token GetOperator();
  Token GetSeparator();
  Token GetKeyword();
  Token GetLiteral();
  Token GetIdentifier();
  Token GetComment();
  Token GetBlockComment();
  Token GetTripleQuoteComment();

  bool HandleNewLineIndent();

  // Shared escape-sequence engine behind UnescapeString/UnescapeBytes.
  // isBytes selects raw-byte semantics (\xNN and octal produce raw bytes,
  // \u/\U rejected); string mode treats \xNN/octal values >= 0x80 as
  // codepoints U+00NN (UTF-8 encoded) and decodes \u/\U into UTF-8.
  std::string UnescapeLiteral(const std::string &str, bool isBytes, const char *kind);
  std::string UnescapeString(const std::string &str);
  std::string UnescapeBytes(const std::string &str);
  std::string EscapeString(const std::string &str);

  // F-string expansion: parse f-string content into multiple tokens
  void ExpandFString(const Token &fstrToken);

  // Read from file.
  std::string filename_;
  std::ifstream sourceFileStream_;
  // Read source directly.
  std::istringstream sourceStringStream_;

  std::string line_;
  size_t lineno_{0};
  size_t column_{0};
  bool eof_{false};
  bool skipWhiteSpace_{false};
  bool scanned_{false};
  // The Python-style indent-block path is dormant by design: SPEC states
  // whitespace has no syntax meaning (brace blocks only), so the flag is
  // pinned off. The dead indent handling remains for the dedent-error
  // diagnostics only.
  bool supportIndent_{false};
  bool keepFStringRaw_{false};
  // Open-bracket depth ({ ( [ across lines, updated on every emitted real
  // separator token). Inside open brackets the layout is bracket-scoped:
  // indentation is pure layout - no indent blocks register, no phony }
  // fires on dedent (a dict literal's trailing colon must not capture the
  // next line as a Python-style block body).
  int bracketDepth_{0};
  std::vector<std::string> indents_;
  // Open indent blocks closed by a dedent whose phony } tokens are still
  // queued: the first close emits one token immediately, every additional
  // closed level drains one phony } here before the next line's content so
  // the parser unwinds exactly one block per token.
  size_t pendingIndentCloses_{0};
  std::vector<Token> tokens_;
};
}  // namespace lexer
}  // namespace lang
#endif  // __LEXER_LEXER_H__