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

#include "lexer.h"

#include <cassert>
#include <fstream>
#include <iomanip>
#include <sstream>

#include "common/common.h"
#include "common/diagnostic.h"
#include "common/env_limits.h"
#include "common/logger.h"

namespace lang {
namespace lexer {
namespace {
// Digit value helpers shared by the escape engine; -1 when the character is
// not a digit of the respective base.
int HexDigitVal(char h) {
  if (h >= '0' && h <= '9') {
    return h - '0';
  }
  if (h >= 'a' && h <= 'f') {
    return h - 'a' + 10;
  }
  if (h >= 'A' && h <= 'F') {
    return h - 'A' + 10;
  }
  return -1;
}

int OctalDigitVal(char o) {
  if (o >= '0' && o <= '7') {
    return o - '0';
  }
  return -1;
}

std::string UnescapeFStringExpressionQuotes(const std::string &expr) {
  // f-string authoring style: {classify(\"error\")} writes the expression's
  // string delimiters escaped. Strip every \" / \' pair; the verbatim
  // reading is tried first by the caller, so this plain strip only runs for
  // expressions that do not lex as-is.
  std::stringstream ss;
  for (size_t i = 0; i < expr.size(); ++i) {
    if (expr[i] == '\\' && i + 1 < expr.size() && (expr[i + 1] == '"' || expr[i + 1] == '\'')) {
      ss << expr[i + 1];
      ++i;
      continue;
    }
    ss << expr[i];
  }
  return ss.str();
}

}  // namespace

Lexer::Lexer(const std::string &filename) : filename_{filename}, sourceFileStream_{std::ifstream()} {
  LOG_D << "filename: " << filename;
  OpenFile(filename);
}

Lexer::Lexer(const char *sourceLines, const std::string &name) : filename_{name}, sourceStringStream_{sourceLines} {
  LOG_D << "sourceLines: " << sourceLines;
}

Lexer::~Lexer() {
  if (sourceFileStream_.is_open()) {
    sourceFileStream_.close();
  }
  LOG_D << "Call ~Lexer";
}

namespace {
const Token MakeIndentFinishToken() {
  // Insert a phony } separator for indent change.
  auto tok = Token{.type = TokenType_Separator};
  tok.data.sp = SpId_RightBrace;
  tok.name = "}[PHONY]";
  LOG_D << "Insert a phony } separator for indent decreasing";
  return tok;
}
}  // namespace

const Token Lexer::NextToken() {
  // Drain queued phony } tokens from a multi-level indent close before any
  // further content: one phony per closed level, in close order.
  if (supportIndent_ && pendingIndentCloses_ > 0) {
    --pendingIndentCloses_;
    return MakeIndentFinishToken();
  }
  // Skip blank line.
  while (IsLineEnd()) {
    if (eof_) {
      // Support indent feature. Handle the last line.
      if (supportIndent_ && !indents_.empty()) {
        pendingIndentCloses_ = indents_.size() - 1;
        indents_.clear();
        return MakeIndentFinishToken();
      }

      LOG_D << "No line any more";
      return Token{.type = TokenType_End};
    }
    ReadLine();

    // Support indent feature. Check the indent when get the new line.
    if (supportIndent_ && HandleNewLineIndent()) {
      return MakeIndentFinishToken();
    }
  }
  return TokenInLine();
}

const std::vector<Token> &Lexer::Tokens() {
  if (scanned_) {
    return tokens_;
  }
  // Diagnostics from the scan phase classify as lex/parse ([AL1xxx]).
  frontend::DiagStageGuard stageGuard{frontend::DiagStage::LexParse};
  for (EVER) {
    auto token = NextToken();
    if (token.type == TokenType_End) {
      LOG_D << "No token anymore";
      break;
    }
    if (token.IsSeparatorSpace()) {
      continue;
    }
    // Track open-bracket depth over real separators only (the indent
    // machinery's phony } carries no brace). Strings/comments/f-strings are
    // other token types, so their bracket characters never count.
    const bool depthSeparator = token.type == TokenType_Separator && token.name != "}[PHONY]";
    const bool opensBracket =
      depthSeparator &&
      (token.data.sp == SpId_LeftBrace || token.data.sp == SpId_LeftParenthesis || token.data.sp == SpId_LeftBracket);
    const bool closesBracket =
      depthSeparator && (token.data.sp == SpId_RightBrace || token.data.sp == SpId_RightParenthesis ||
                         token.data.sp == SpId_RightBracket);
    // Expand f-string into string concatenation tokens (the parser wants
    // the token run; the formatter opts out to keep source-faithful slices).
    if (token.type == TokenType_Literal && token.data.lt == LiteralId_fstr && !keepFStringRaw_) {
      ExpandFString(token);
    } else {
      LOG_D << "# token: " << token.name << "\t\t\t[" << ToStr(&token) << "]";
      tokens_.emplace_back(std::move(token));
    }
    if (opensBracket) {
      ++bracketDepth_;
    } else if (closesBracket && bracketDepth_ > 0) {
      --bracketDepth_;
    }
  }
  scanned_ = true;
  return tokens_;
}

void Lexer::ExpandFString(const Token &fstrToken) {
  // Every nesting level builds a sub-Lexer whose ExpandFString recursion
  // runs on the native stack; without a ceiling a deeply nested
  // interpolation chain overflows it with no diagnostic. The limit shares
  // the parser's AL_PARSE_DEPTH knob.
  static const int kMaxFStringNesting = static_cast<int>(ResolveEnvLimit("AL_PARSE_DEPTH", 1000));
  static thread_local int tFStringNesting = 0;
  if (tFStringNesting >= kMaxFStringNesting) {
    frontend::RaiseFrontendFatal(
      filename_, fstrToken.lineStart, fstrToken.columnStart, 1,
      "f-string interpolation nesting too deep (limit " + std::to_string(kMaxFStringNesting) + ")");
  }
  ++tFStringNesting;
  struct NestGuard {
    NestGuard() = default;
    ~NestGuard() { --tFStringNesting; }
  } nestGuard;

  // Expand f-string into: str1 + expr1 + str2 + expr2 + ...
  // Example: %"Hello {name}, age={age}" -> "Hello " + name + ", age=" + age
  // Supports {{ -> literal {, }} -> literal }

  const std::string &content = fstrToken.name;
  size_t pos = 0;
  size_t len = content.length();
  bool needPlus = false;

  // Track the real source line/column of each interpolation: multi-line
  // f-strings embed literal '\n' in content, so the '{' of an interpolation
  // can sit on a later line than fstrToken.lineStart.
  int curLine = fstrToken.lineStart;  // 1-based line of content[pos] in the file
  size_t lineStartIdx = 0;            // content index of the first char of curLine

  // Accumulates text content between interpolation expressions.
  std::string textBuf;

  auto flushText = [&]() {
    if (textBuf.empty()) {
      return;
    }
    textBuf = UnescapeString(textBuf);
    if (needPlus) {
      Token plusToken = TraverseOpTable("+");
      plusToken.lineStart = fstrToken.lineStart;
      plusToken.lineEnd = fstrToken.lineEnd;
      plusToken.columnStart = fstrToken.columnStart;
      plusToken.columnEnd = fstrToken.columnEnd;
      tokens_.emplace_back(std::move(plusToken));
    }
    Token textToken;
    textToken.type = TokenType_Literal;
    textToken.data.lt = LiteralId_str;
    textToken.name = textBuf;
    textToken.lineStart = fstrToken.lineStart;
    textToken.lineEnd = fstrToken.lineEnd;
    textToken.columnStart = fstrToken.columnStart;
    textToken.columnEnd = fstrToken.columnEnd;
    tokens_.emplace_back(std::move(textToken));
    textBuf.clear();
    needPlus = true;
  };

  while (pos < len) {
    char c = content[pos];

    if (c == '{') {
      if (pos + 1 < len && content[pos + 1] == '{') {
        // Escaped brace: {{ -> literal {
        textBuf += '{';
        pos += 2;
        continue;
      }
      // Start of interpolation expression.
      flushText();
      // Find matching } accounting for nested braces (e.g. dict/set
      // literals inside the interpolation expression) and string literals
      // inside those nested braces. The old scan counted braces without
      // looking at quotes, so {"a}b"} closed the interpolation at the }
      // inside the string literal and re-lexed the tail as stray tokens.
      size_t endBrace = std::string::npos;
      {
        int depth = 1;
        char quoteChar = 0;
        for (size_t i = pos + 1; i < len; ++i) {
          char ch = content[i];
          if (quoteChar != 0) {
            if (ch == '\\') {
              ++i;  // Skip the escaped character inside the string.
              continue;
            }
            if (ch == quoteChar) {
              quoteChar = 0;
            }
            continue;
          }
          if (ch == '\\' && i + 1 < len && (content[i + 1] == '\'' || content[i + 1] == '"')) {
            // Authoring-style escaped quote: a literal quote character in
            // the expression, not a string-state opener.
            ++i;
            continue;
          }
          if (ch == '\'' || ch == '"') {
            quoteChar = ch;
            continue;
          }
          if (ch == '{') {
            ++depth;
          } else if (ch == '}') {
            --depth;
            if (depth == 0) {
              endBrace = i;
              break;
            }
          }
        }
      }
      if (endBrace == std::string::npos) {
        frontend::RaiseFrontendFatal(filename_, fstrToken.lineStart, fstrToken.columnStart, 1,
                                     "unmatched '{' in f-string");
      }
      std::string expr = content.substr(pos + 1, endBrace - pos - 1);
      // An empty interpolation expands to zero tokens ("a{}b" became "ab"),
      // silently editing the program text; reject it instead.
      bool exprBlank = true;
      for (char ch : expr) {
        if (ch != ' ' && ch != '\t' && ch != '\n') {
          exprBlank = false;
          break;
        }
      }
      if (exprBlank) {
        frontend::RaiseFrontendFatal(filename_, fstrToken.lineStart, fstrToken.columnStart, 1,
                                     "empty '{}' interpolation in f-string");
      }
      if (!expr.empty()) {
        if (needPlus) {
          Token plusToken = TraverseOpTable("+");
          plusToken.lineStart = fstrToken.lineStart;
          plusToken.lineEnd = fstrToken.lineEnd;
          plusToken.columnStart = fstrToken.columnStart;
          plusToken.columnEnd = fstrToken.columnEnd;
          tokens_.emplace_back(std::move(plusToken));
        }
        // Real source position of this interpolation's '{' (0-based column).
        int exprLine = curLine;
        int exprBraceCol;
        if (curLine == fstrToken.lineStart) {
          exprBraceCol = fstrToken.columnStart + 2 + static_cast<int>(pos);
        } else {
          exprBraceCol = static_cast<int>(pos) - static_cast<int>(lineStartIdx);
        }
        // Re-lex the extracted expression. Two legitimate readings exist:
        //  1. verbatim (escapes intact) - {m["a\"b"]} where the \" is a
        //     genuine escaped quote inside a string of the expression;
        //  2. unescaped f-string authoring style - {classify("error")} may
        //     be written {classify(\"error\")} with the string delimiters
        //     escaped, which only parses after stripping those backslashes.
        // Try verbatim first; on a rejection retry the unescaped reading.
        std::string wrapped = "fstr(" + expr + ")";
        std::vector<Token> exprTokens;
        {
          // Probe the reading choice on this level's syntax only: raw
          // f-string mode keeps a nested interpolation from re-entering the
          // expansion recursion (a probe that descends would branch the
          // probe/real tree per level - exponential re-lexing for a deep
          // chain). The real lex below expands nested f-strings and carries
          // the nesting-depth cap. The probe must not print its rejection: a
          // swallowed diagnostic would pollute CLI output with an error for
          // code that compiles.
          bool exprLexed = false;
          {
            frontend::DiagnosticSink probeSink;
            frontend::FrontendDiagGuard diagGuard{&probeSink};
            try {
              Lexer tryLexer(wrapped.c_str());
              tryLexer.SetKeepFStringRaw(true);
              (void)tryLexer.Tokens();
              exprLexed = true;
            } catch (const frontend::FrontendFatal &) {
              exprLexed = false;
            }
          }
          if (!exprLexed) {
            wrapped = "fstr(" + UnescapeFStringExpressionQuotes(expr) + ")";
          }
          Lexer exprLexer(wrapped.c_str());
          exprTokens = exprLexer.Tokens();
        }
        // The sub-lexer numbers its synthetic single-line string from line 1,
        // so its tokens must be shifted back onto the real source position of
        // the interpolation -- otherwise instruction linenos and error spans
        // inside {...} all point at line 1 (visible via debug.where()).
        const int lineOffset = exprLine - 1;
        // Expression first char sits at synthetic column 5 (after "fstr(");
        // map it onto the file column right after '{'.
        const int colOffset = (exprBraceCol + 1) - 5;
        for (const Token &t : exprTokens) {
          Token ot = t;
          ot.lineStart += lineOffset;
          ot.lineEnd += lineOffset;
          if (t.lineStart == 1) {
            ot.columnStart += colOffset;
            ot.columnEnd += colOffset;
          }
          tokens_.emplace_back(std::move(ot));
        }
        needPlus = true;
      }
      // Advance the source-line tracker over newlines inside the expression
      // span (multi-line interpolations) so a later '{' still maps correctly.
      for (size_t k = pos + 1; k < endBrace; ++k) {
        if (content[k] == '\n') {
          ++curLine;
          lineStartIdx = k + 1;
        }
      }
      pos = endBrace + 1;

    } else if (c == '}') {
      if (pos + 1 < len && content[pos + 1] == '}') {
        // Escaped brace: }} -> literal }
        textBuf += '}';
        pos += 2;
        continue;
      }
      // Single } in f-string text -> error
      frontend::RaiseFrontendFatal(filename_, fstrToken.lineStart, fstrToken.columnStart, 1,
                                   "unexpected '}' in f-string");

    } else {
      if (c == '\n') {
        // Multi-line f-string: keep the newline in the text, but advance the
        // real source line tracker so a later '{' maps to its actual line.
        ++curLine;
        lineStartIdx = pos + 1;
      }
      textBuf += c;
      ++pos;
    }
  }

  flushText();
}

// If block end, return true.
bool Lexer::HandleNewLineIndent() {
  column_ += SkipWhiteSpace(line_.c_str() + column_);
  if (bracketDepth_ > 0) {
    // Inside open brackets the layout is bracket-scoped: the new line's
    // indentation registers nothing (no indent block, no phony } on the
    // later dedent) - a dict literal's trailing colon must not capture the
    // next line as a Python-style block body.
    LOG_D << "Inside open brackets (depth " << bracketDepth_ << "), indent ignored";
    return false;
  }
  if (column_ == 0 && indents_.empty()) {  // No indent at all.
    // Ignore.
    LOG_D << "No indent at all, column_: " << column_;
  } else if (column_ == 0 && !indents_.empty()) {  // No indent, but
                                                   // there're previous indents.
    // Module-level line: close every open block, one phony } each (the
    // first returns through this call, the rest drain at NextToken).
    pendingIndentCloses_ += indents_.size() - 1;
    indents_.clear();
    LOG_D << "Block end, column_: " << column_;
    return true;
  } else if (column_ != 0 && indents_.empty()) {  // New indent, and no previous
                                                  // indent. Just record indent.
    if (!tokens_.empty()) {
      const auto &currentTok = tokens_.back();
      if (currentTok.IsIndentBlockStart()) {
        std::string indent = std::string(line_, 0, column_);
        LOG_D << "New block start, " << indent.size() << ", column_: " << column_;
        indents_.emplace_back(std::move(indent));
      }
    }
  } else if (column_ != 0 && !indents_.empty()) {  // New indent, and there's previous indents.
    // Compare the indent and previous indent firstly.
    std::string indent = std::string(line_, 0, column_);
    auto lastIndentLen = indents_.back().size();
    auto currentIndentLen = indent.size();
    LOG_D << "lastIndentLen: " << lastIndentLen << ", currentIndentLen: " << currentIndentLen
          << ", column_: " << column_;
    if (lastIndentLen > currentIndentLen) {  // Block end.
      // Close EVERY open level wider than this line's indent - the old
      // single-pop left a multi-level dedent's line attached one block too
      // deep. After closing, the remaining stack top must EQUAL this
      // line's width: a width between two open levels (a 3-space line with
      // 2- and 4-space blocks open) matches no block and used to be
      // accepted silently with the statement landing in the wrong block.
      indents_.pop_back();
      while (!indents_.empty() && indents_.back().size() > currentIndentLen) {
        indents_.pop_back();
        ++pendingIndentCloses_;
      }
      if (!indents_.empty() && indents_.back().size() != currentIndentLen) {
        frontend::RaiseFrontendFatal(filename_, lineno_, 0, static_cast<int>(currentIndentLen),
                                     "unindent does not match any outer indentation level");
      }
      LOG_D << "Block end, " << lastIndentLen << ", " << currentIndentLen << ", column_: " << column_;
      return true;
    } else if (lastIndentLen < currentIndentLen) {  // New block.
                                                    // Record the indent.
      if (!tokens_.empty()) {
        const auto &currentTok = tokens_.back();
        if (currentTok.IsIndentBlockStart()) {
          LOG_D << "New block start, " << lastIndentLen << ", " << currentIndentLen << ", column_: " << column_;
          indents_.emplace_back(std::move(indent));
        } else {
          // A line deeper than the current block with no block-opener
          // before it: the extra indent registers nothing and the
          // statement would silently join the current block.
          frontend::RaiseFrontendFatal(filename_, lineno_, 0, static_cast<int>(currentIndentLen),
                                       "unexpected indentation (no block opener at this depth)");
        }
      }
    } else {  // Same indent, ignore.
      LOG_D << "Same indent: '" << indent << "', " << lastIndentLen << ", " << currentIndentLen
            << ", column_: " << column_;
    }
  }
  return false;
}

const Token Lexer::TokenInLine() {
  if (skipWhiteSpace_) {
    column_ += SkipWhiteSpace(line_.c_str() + column_);
    if (IsLineEnd()) {
      return Token{.type = TokenType_End};
    }
  }

  Token token = GetComment();
  if (token.type != TokenType_End) {
    if (token.lineStart == token.lineEnd) {  // Not multiple lines.
      assert(token.len == token.name.size());
      column_ += token.len;
    }
    return token;
  }
  token = GetOperator();
  if (token.type != TokenType_End) {
    assert(token.len == token.name.size());
    column_ += token.len;
    return token;
  }
  token = GetSeparator();
  if (token.type != TokenType_End) {
    assert(token.len == token.name.size());
    column_ += token.len;
    return token;
  }
  token = GetKeyword();
  if (token.type != TokenType_End) {
    assert(token.len == token.name.size());
    column_ += token.len;
    return token;
  }
  token = GetLiteral();
  if (token.type != TokenType_End) {
    if (token.lineStart == token.lineEnd) {  // Not multiple lines.
      assert(token.len >= token.name.size());
      column_ += token.len;
      // Glued numeric suffixes ("5:str") already span the full suffix in
      // token.len - they are not quoted, so no quote columns to swallow.
      if (token.data.lt == LiteralId_str && !token.gluedTypeSuffix) {
        column_ += 2;          // Swallow two ' or " for string literal.
        token.columnEnd += 2;  // Include closing quote in span
      }
      if (token.data.lt == LiteralId_fstr) {
        column_ += 3;          // Swallow prefix (% or f) and two ' or " for f-string literal.
        token.columnEnd += 3;  // Include prefix and closing quote in span
      }
      if (token.data.lt == LiteralId_bytes && !token.gluedTypeSuffix) {
        column_ += 3;          // Swallow b prefix and two ' or " for byte string literal.
        token.columnEnd += 3;  // Include prefix and closing quote in span
      }
    }
    if (token.data.lt == LiteralId_str && !token.gluedTypeSuffix) {
      token.name = UnescapeString(token.name);
    }
    if (token.data.lt == LiteralId_bytes && !token.gluedTypeSuffix) {
      token.name = UnescapeBytes(token.name);
    }
    return token;
  }
  token = GetIdentifier();
  if (token.type != TokenType_End) {
    assert(token.len == token.name.size());
    column_ += token.len;
    return token;
  }

  // Not match any excepted token
  std::stringstream ss;
  const unsigned char badByte = static_cast<unsigned char>(line_[column_]);
  if (badByte >= 0x80) {
    // Multi-byte world: show the raw bytes in hex plus the codepoint when a
    // valid sequence is present (a legal-but-disallowed character such as
    // '©'), or an explicit invalid-UTF-8 marker otherwise. Raw bytes printed
    // as-is render as terminal mojibake and are hard to search in docs.
    uint32_t cp;
    int seqLen;
    if (DecodeUtf8Sequence(line_.c_str() + column_, line_.size() - column_, &cp, &seqLen)) {
      ss << "unrecognized character '";
      for (int k = 0; k < seqLen; ++k) {
        const unsigned char b = static_cast<unsigned char>(line_[column_ + k]);
        ss << "\\x" << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
      }
      ss << std::dec << "' (U+" << std::hex << std::setw(4) << std::setfill('0') << cp << std::dec << ")";
    } else {
      ss << "unrecognized character '\\x" << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(badByte)
         << std::dec << "' (invalid UTF-8 sequence)";
    }
  } else if (badByte < 0x20 || badByte == 0x7F) {
    // Control characters are invisible when printed raw (a lone '\r' used
    // to render as "unrecognized character ''"). Show the escaped hex form
    // so the diagnostic is searchable and self-explanatory.
    ss << "unrecognized character '\\x" << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(badByte)
       << std::dec << "'";
  } else {
    ss << "unrecognized character '" << line_[column_] << "'";
  }
  frontend::RaiseFrontendFatal(filename_, lineno_, column_, 1, ss.str());
}

void Lexer::OpenFile(const std::string &filename) {
  sourceFileStream_.open(filename);
  if ((sourceFileStream_.rdstate() & std::ifstream::failbit) != 0) {
    frontend::RaiseFrontendFatal(filename, 0, 0, 1, "fail to open file.");
  }
}

void Lexer::ReadLine() {
  column_ = 0;
  if (!filename_.empty() && sourceFileStream_.is_open()) {
    std::getline(sourceFileStream_, line_);
    LOG_D << "-------------line-------------: \"" << line_ << "\"";
    if ((sourceFileStream_.rdstate() & std::ifstream::eofbit) != 0) {
      LOG_D << "Reach end of file for " << filename_;
      eof_ = true;
    } else if ((sourceFileStream_.rdstate() & std::ifstream::failbit) != 0) {
      frontend::RaiseFrontendFatal(filename_, lineno_, 0, 1, "fail to read line.");
    }
  } else {
    std::getline(sourceStringStream_, line_, '\n');
    LOG_D << "-------------line-------------: \"" << line_ << "\"";
    if ((sourceStringStream_.rdstate() & std::ifstream::eofbit) != 0) {
      LOG_D << "Reach end of string lines";
      eof_ = true;
    } else if ((sourceStringStream_.rdstate() & std::ifstream::failbit) != 0) {
      frontend::RaiseFrontendFatal(filename_, lineno_, 0, 1, "fail to read line.");
    }
  }
  // Strip a trailing '\r' (CRLF line ending). getline splits on '\n' only,
  // so a Windows-edited source leaves '\r' as the last byte of each line;
  // the lexer has no token branch for it and dies with an invisible
  // "unrecognized character". Normalizing here (both the file path and the
  // string-stream path used by eval) makes CRLF sources parse identically
  // to LF. A lone '\r' not followed by '\n' cannot survive getline either
  // (getline only consumes '\n'), so it stays inside the line and keeps its
  // current unrecognized-character error.
  if (!line_.empty() && line_.back() == '\r') {
    line_.pop_back();
  }
  // Skip a leading UTF-8 BOM (EF BB BF) on the first line only. Mirrors the
  // language's other input paths (VM stdin BOM strip -- StripStdinBom and
  // StripStdinBomCrossChunk, fs.readFile, stdlib
  // module sources): a BOM-prefixed source file must compile identically to
  // the same file without one. Windows toolchains (Notepad, PowerShell 5.1
  // Out-File, some VS configs) emit BOM'd UTF-8 by default.
  // Only the file-start preamble is stripped; a BOM appearing mid-file keeps
  // its current (error) behavior — no new semantics introduced.
  if (lineno_ == 0 && line_.size() >= 3 && static_cast<unsigned char>(line_[0]) == 0xEF &&
      static_cast<unsigned char>(line_[1]) == 0xBB && static_cast<unsigned char>(line_[2]) == 0xBF) {
    line_.erase(0, 3);
  }
  ++lineno_;
}

bool Lexer::IsLineEnd() const { return line_.empty() || column_ == line_.length(); }

void Lexer::SetLineInfo(TokenPtr token) {
  token->lineStart = token->lineEnd = lineno_;
  token->columnStart = column_;
  token->columnEnd = column_ + token->name.size();
}

Token Lexer::GetOperator() {
  // Check for %" or %' (f-string with % prefix) before matching operators
  const char *p = line_.c_str() + column_;
  if (*p == '%' && (*(p + 1) == '\"' || *(p + 1) == '\'')) {
    return Token{.type = TokenType_End};
  }
  Token tok = TraverseOpTable(p);
  SetLineInfo(&tok);
  return tok;
}

Token Lexer::GetSeparator() {
  Token tok = TraverseSpTable(line_.c_str() + column_);
  SetLineInfo(&tok);
  return tok;
}

Token Lexer::GetKeyword() {
  Token tok = TraverseKwTable(line_.c_str() + column_);
  SetLineInfo(&tok);
  return tok;
}

Token Lexer::GetLiteral() {
  Token tok = FindLiteral(line_.c_str() + column_);
  SetLineInfo(&tok);
  if (tok.type == TokenType_InvalidString) {
    // Exception here. The token name carries a ready-made message when the
    // scanner diagnosed a specific defect (e.g. trailing-dot float);
    // otherwise it is the generic malformed-literal error.
    frontend::RaiseFrontendFatal(filename_, lineno_, column_, 1,
                                 tok.name.empty() ? "unexpected literal string format." : tok.name);
  }
  if (tok.type != TokenType_ContinuousString) {
    return tok;
  }
  // String across multiple lines.
  // Detect f-string by checking if the source started with %" / %' / f" / f'
  // and byte string by b" / b'
  bool isFString = false;
  bool isByteString = false;
  if (!line_.empty() && column_ < line_.length()) {
    const char *src = line_.c_str() + column_;
    isFString = ((src[0] == '%' || src[0] == 'f') && (src[1] == '"' || src[1] == '\''));
    isByteString = ((src[0] == 'b') && (src[1] == '"' || src[1] == '\''));
  }
  int lineno = lineno_;
  int column = column_;
  for (EVER) {
    if (eof_) {
      // Exception here.
      frontend::RaiseFrontendFatal(filename_, lineno, column, 1,
                                   "unexpected end of file during "
                                   "scanning multiple lines string.");
    }
    ReadLine();
    // Escape-aware scan for the closing quote: a continuation line may hold
    // \" (or \') as string content. The first line's scan is escape-aware
    // (the literal matcher), but this loop used a blind strchr, so the
    // escaped quote terminated the string mid-content and the rest of the
    // line re-lexed as code tokens.
    const char *lineData = line_.c_str();
    const char *scan = lineData;
    const char *closePos = nullptr;
    while (*scan != '\0') {
      if (*scan == '\\') {
        // Skip the escaped character (a trailing backslash stays content).
        if (scan[1] != '\0') {
          scan += 2;
        } else {
          ++scan;
        }
        continue;
      }
      if (*scan == *tok.data.str) {
        closePos = scan;
        break;
      }
      ++scan;
    }
    if (closePos != nullptr) {  // Found the end of string.
      tok.name.append(1, '\n');
      auto len = closePos - lineData;  // No ' or ".
      tok.name.append(lineData, len);
      tok.type = TokenType_Literal;
      tok.data.lt = isFString ? LiteralId_fstr : (isByteString ? LiteralId_bytes : LiteralId_str);
      tok.lineEnd = lineno_;
      tok.columnEnd = closePos - lineData;
      column_ += len + 1;  // With closing ' or ".
      return tok;
    } else {
      tok.name.append(1, '\n');
      tok.name.append(line_.c_str());
    }
  }
  return tok;
}

Token Lexer::GetBlockComment() {
  const char *start = line_.c_str() + column_;
  size_t remaining = line_.length() - column_;

  if (remaining < 2 || start[0] != '/' || start[1] != '*') {
    return Token{.type = TokenType_End};
  }

  Token tok{.type = TokenType_Comment};
  tok.start = start;
  tok.lineStart = lineno_;
  tok.columnStart = column_;

  // Check for */ on current line
  const char *end = strstr(start + 2, "*/");
  if (end != nullptr) {
    tok.len = end - start + 2;
    tok.name.assign(start, tok.len);
    tok.lineEnd = lineno_;
    tok.columnEnd = column_ + tok.len;
    return tok;
  }

  // Multi-line: consume everything until */
  tok.name.assign(start, remaining);
  for (EVER) {
    if (eof_) {
      frontend::RaiseFrontendFatal(filename_, tok.lineStart, tok.columnStart, 1,
                                   "unexpected end of file during scanning block comment.");
    }
    ReadLine();
    end = strstr(line_.c_str(), "*/");
    if (end != nullptr) {
      size_t endPos = end - line_.c_str() + 2;
      tok.name.append(line_.c_str(), endPos);
      tok.len = 0;
      tok.lineEnd = lineno_;
      tok.columnEnd = endPos;
      column_ = endPos;
      return tok;
    }
    tok.name.append(1, '\n');
    tok.name.append(line_.c_str());
  }
}

Token Lexer::GetTripleQuoteComment() {
  const char *start = line_.c_str() + column_;
  size_t remaining = line_.length() - column_;

  if (remaining < 3) {
    return Token{.type = TokenType_End};
  }

  char quote = start[0];
  if (quote != '\'' && quote != '"') {
    return Token{.type = TokenType_End};
  }
  if (start[1] != quote || start[2] != quote) {
    return Token{.type = TokenType_End};
  }

  Token tok{.type = TokenType_Comment};
  tok.start = start;
  tok.lineStart = lineno_;
  tok.columnStart = column_;

  // Build closing sequence: """ or '''
  std::string closeSeq;
  closeSeq.append(3, quote);

  // Check for closing on same line (after opening)
  const char *end = strstr(start + 3, closeSeq.c_str());
  if (end != nullptr) {
    tok.len = end - start + 3;
    tok.name.assign(start, tok.len);
    tok.lineEnd = lineno_;
    tok.columnEnd = column_ + tok.len;
    return tok;
  }

  // Multi-line: consume everything until closing sequence
  tok.name.assign(start, remaining);
  for (EVER) {
    if (eof_) {
      frontend::RaiseFrontendFatal(filename_, tok.lineStart, tok.columnStart, 1,
                                   "unexpected end of file during scanning triple-quote comment.");
    }
    ReadLine();
    end = strstr(line_.c_str(), closeSeq.c_str());
    if (end != nullptr) {
      size_t endPos = end - line_.c_str() + 3;
      tok.name.append(line_.c_str(), endPos);
      tok.len = 0;
      tok.lineEnd = lineno_;
      tok.columnEnd = endPos;
      column_ = endPos;
      return tok;
    }
    tok.name.append(1, '\n');
    tok.name.append(line_.c_str());
  }
}

Token Lexer::GetIdentifier() {
  Token tok = FindIdentifier(line_.c_str() + column_);
  SetLineInfo(&tok);
  return tok;
}

Token Lexer::GetComment() {
  // Try line comments (#, //)
  Token tok = FindComment(line_.c_str() + column_, line_.length() - column_);
  if (tok.type != TokenType_End) {
    SetLineInfo(&tok);
    return tok;
  }
  // Try /* block comment
  tok = GetBlockComment();
  if (tok.type != TokenType_End) {
    return tok;
  }
  // Try ''' / """ block comment
  tok = GetTripleQuoteComment();
  if (tok.type != TokenType_End) {
    return tok;
  }
  return tok;
}

std::string Lexer::UnescapeString(const std::string &str) { return UnescapeLiteral(str, false, "string literal"); }

std::string Lexer::UnescapeBytes(const std::string &str) { return UnescapeLiteral(str, true, "bytes literal"); }

std::string Lexer::UnescapeLiteral(const std::string &str, bool isBytes, const char *kind) {
  if (str.find('\\') == std::string::npos) {
    return str;
  }
  std::stringstream ss;
  std::string::const_iterator it = str.cbegin();

  // Report an escape-sequence error anchored at the backslash whose content
  // index is escPos (str[escPos] == '\\'), then abort the compile. `head` is
  // the full message up to the quoted literal. The column math mirrors the
  // historical standalone-\x implementation: column_ points just past the
  // closing quote, so back off by the remaining raw content and the opening
  // quote.
  auto escError = [&](size_t escPos, const std::string &head) {
    // The column math mirrors the historical standalone-\x implementation:
    // column_ points just past the closing quote, so back off by the
    // remaining raw content and the opening quote. Clamped to 1: a column
    // underflow (size_t wrap at the source's first line) rendered as
    // 18446744073709551616-scale garbage and made the diagnostic useless.
    size_t back = (str.size() - escPos) + 1;
    size_t colPos = column_ >= back + 1 ? column_ - back : 1;
    std::stringstream es;
    es << head << ": '" << str << "', position: " << escPos << ", col: " << colPos;
    frontend::RaiseFrontendFatal(filename_, lineno_, static_cast<int>(colPos), 1, es.str());
  };

  while (it != str.cend()) {
    char c = *it++;
    if (c != '\\') {
      ss << c;
      continue;
    }
    const size_t escPos = static_cast<size_t>(std::distance(str.cbegin(), it - 1));
    if (it == str.cend()) {
      // Lone trailing backslash at the end of the literal content.
      escError(escPos, std::string("unexpected ") + kind);
    }
    const char esc = *it++;
    if (esc == '\n' || esc == '\r') {
      // Backslash at end of line: content, not an escape (the string-scan
      // loop already treats the trailing backslash as content, so the
      // processor must agree - the backslash and the line break both stay
      // in the value, matching the multi-line string contract).
      ss << '\\';
      ss << esc;
      continue;
    }
    // https://en.cppreference.com/w/cpp/language/escape
    switch (esc) {
      case '\'':
        c = '\'';
        break;
      case '"':
        c = '\"';
        break;
      case '?':
        c = '\?';
        break;
      case '\\':
        c = '\\';
        break;
      case 'a':
        c = '\a';
        break;
      case 'b':
        c = '\b';
        break;
      case 'e':
        c = '\x1b';
        break;
      case 'f':
        c = '\f';
        break;
      case 'n':
        c = '\n';
        break;
      case 'r':
        c = '\r';
        break;
      case 't':
        c = '\t';
        break;
      case 'v':
        c = '\v';
        break;
      case 'x': {
        // \xNN hex escape - exactly two hex digits. For strings it produces
        // the codepoint U+00NN (values >= 0x80 are UTF-8 encoded); for byte
        // strings it is the raw byte 0xNN.
        if (it == str.cend() || it + 1 >= str.cend()) {
          escError(escPos, std::string("incomplete \\x escape in ") + kind);
        }
        int hi = HexDigitVal(*it);
        int lo = HexDigitVal(*(it + 1));
        if (hi < 0 || lo < 0) {
          escError(escPos, std::string("invalid \\x escape in ") + kind);
        }
        const unsigned value = static_cast<unsigned>((hi << 4) | lo);
        it += 2;
        if (!isBytes && value >= 0x80) {
          // Strings: \xNN is a codepoint U+00NN, so values >= 0x80 need
          // UTF-8 encoding (2 bytes for the BMP range reachable here).
          std::string encoded;
          AppendCodepointUtf8(encoded, value);
          ss << encoded;
          continue;
        }
        c = static_cast<char>(value);
        break;
      }
      case 'u':
      case 'U': {
        // \uXXXX (4 hex digits) / \UXXXXXXXX (8 hex digits) unicode escapes:
        // decode the codepoint and emit its UTF-8 encoding. Only valid in
        // string literals (bytes literals are raw data, matching Python).
        const int digitCount = (esc == 'u') ? 4 : 8;
        if (isBytes) {
          escError(escPos, std::string("\\") + esc + " escape is not supported in " + kind);
        }
        if (str.cend() - it < digitCount) {
          escError(escPos, std::string("incomplete \\") + esc + " escape in " + kind);
        }
        uint32_t cp = 0;
        for (int k = 0; k < digitCount; ++k) {
          const int d = HexDigitVal(*it);
          if (d < 0) {
            escError(escPos, std::string("invalid \\") + esc + " escape in " + kind);
          }
          cp = (cp << 4) | static_cast<uint32_t>(d);
          ++it;
        }
        if (esc == 'U' && cp > 0x10FFFF) {
          escError(escPos, std::string("invalid \\U escape (codepoint out of Unicode range) in ") + kind);
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) {
          // Surrogate handling: a high surrogate followed by a low surrogate
          // escape combines into one astral codepoint (Python/JSON style);
          // anything else is a lone surrogate and stays a compile error so
          // string literals always hold valid UTF-8.
          bool paired = false;
          if (esc == 'u' && cp <= 0xDBFF && str.cend() - it >= 6 && *it == '\\' && *(it + 1) == 'u') {
            uint32_t lo = 0;
            bool digitsOk = true;
            for (int k = 0; k < 4; ++k) {
              const int d = HexDigitVal(*(it + 2 + k));
              if (d < 0) {
                digitsOk = false;
                break;
              }
              lo = (lo << 4) | static_cast<uint32_t>(d);
            }
            if (!digitsOk) {
              escError(static_cast<size_t>(std::distance(str.cbegin(), it)),
                       std::string("incomplete \\u escape in ") + kind);
            }
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              it += 6;
              paired = true;
            }
          }
          if (!paired) {
            escError(escPos, std::string("invalid \\u escape (lone surrogate) in ") + kind);
          }
        }
        std::string encoded;
        AppendCodepointUtf8(encoded, cp);
        ss << encoded;
        continue;
      }
      case '0':
      case '1':
      case '2':
      case '3':
      case '4':
      case '5':
      case '6':
      case '7': {
        // Octal escape - one to three octal digits (this case consumed the
        // first), value capped at 0o377. Strings treat it as codepoint
        // U+00NN (values >= 0x80 UTF-8 encoded); bytes take the raw byte.
        int value = OctalDigitVal(esc);
        int digits = 1;
        while (digits < 3 && it != str.cend() && OctalDigitVal(*it) >= 0) {
          value = (value << 3) | OctalDigitVal(*it);
          ++digits;
          ++it;
        }
        if (value > 0377) {
          escError(escPos, std::string("octal escape value out of range (max \\377) in ") + kind);
        }
        if (!isBytes && value >= 0x80) {
          std::string encoded;
          AppendCodepointUtf8(encoded, static_cast<uint32_t>(value));
          ss << encoded;
          continue;
        }
        c = static_cast<char>(value);
        break;
      }
      default: {
        // Invalid or unsupported escape sequence; name the offending escape
        // in the message (kept greppable via the "unexpected <kind>" prefix).
        escError(escPos, "unexpected " + std::string(kind) + " (\\" + std::string(1, esc) + ")");
      }
    }
    ss << c;
  }
  return ss.str();
}

std::string Lexer::EscapeString(const std::string &str) { return ConvertEscapeString(str); }

void Lexer::Dump() {
  std::cout << "--------------------" << std::endl;
  std::cout << "------ token -------" << std::endl;
  for (const auto &token : Tokens()) {
    if (token.type == TokenType_End) {
      LOG_D << "No token anymore";
      break;
    }
    if (token.IsSeparatorSpace()) {
      continue;
    }
    std::string escapeName = EscapeString(token.name);
    std::cout << std::setfill(' ') << std::setw(30) << std::left << escapeName << "[" << ToStr(&token) << "]"
              << std::endl;
  }
}
}  // namespace lexer
}  // namespace lang
