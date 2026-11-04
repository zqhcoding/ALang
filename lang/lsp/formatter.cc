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

#include "lsp/formatter.h"

#include <cassert>

#include "common/diagnostic.h"
#include "lsp/position.h"

namespace lang {
namespace lsp {

namespace {

using namespace lexer;

// Exact source slice of one token, from the document text. Single-line
// tokens slice their line; multi-line tokens (block comments, multi-line
// strings) join the covered lines with '\n'.
std::string SliceToken(const std::string &text, const frontend::LineTable &lines, const lexer::Token &tok) {
  const int startLine = tok.lineStart - 1;
  const int endLine = tok.lineEnd - 1;
  if (startLine < 0 || startLine >= lines.LineCount()) {
    return tok.name;
  }
  if (endLine <= startLine) {
    const std::string_view lineText = lines.LineText(startLine);
    const size_t col = static_cast<size_t>(tok.columnStart < 0 ? 0 : tok.columnStart);
    size_t len = static_cast<size_t>(tok.columnEnd > tok.columnStart ? tok.columnEnd - tok.columnStart : 1);
    if (col > lineText.size()) {
      return tok.name;
    }
    if (col + len > lineText.size()) {
      len = lineText.size() - col;
    }
    return std::string(lineText.substr(col, len));
  }
  // Multi-line: from (startLine, columnStart) through (endLine, columnEnd).
  std::string out;
  for (int l = startLine; l <= endLine && l < lines.LineCount(); ++l) {
    const std::string_view lineText = lines.LineText(l);
    if (l == startLine) {
      const size_t col = static_cast<size_t>(tok.columnStart < 0 ? 0 : tok.columnStart);
      if (col < lineText.size()) {
        out += std::string(lineText.substr(col));
      }
    } else if (l == endLine) {
      const size_t end = static_cast<size_t>(tok.columnEnd < 0 ? lineText.size() : tok.columnEnd);
      out += std::string(lineText.substr(0, end < lineText.size() ? end : lineText.size()));
    } else {
      out += std::string(lineText);
    }
    if (l != endLine) {
      out += '\n';
    }
  }
  return out;
}

bool IsOpenBracket(const FormatToken &t) {
  return t.token.type == TokenType_Separator &&
         (t.token.data.sp == SpId_LeftParenthesis || t.token.data.sp == SpId_LeftBracket ||
          t.token.data.sp == SpId_LeftBrace);
}

bool IsCloseBracket(const FormatToken &t) {
  return t.token.type == TokenType_Separator &&
         (t.token.data.sp == SpId_RightParenthesis || t.token.data.sp == SpId_RightBracket ||
          t.token.data.sp == SpId_RightBrace);
}

// Statement keywords that may directly follow a `}` on the same line.
bool IsElseLike(const FormatToken &t) {
  return t.token.type == TokenType_Keyword &&
         (t.token.data.kw == lexer::KwId_else || t.token.data.kw == lexer::KwId_elif);
}

// A call/index opening paren attaches to the previous value token.
bool OpensCall(const FormatToken &prev, const FormatToken &cur) {
  if (cur.token.type != TokenType_Separator) {
    return false;
  }
  if (cur.token.data.sp != SpId_LeftParenthesis && cur.token.data.sp != SpId_LeftBracket) {
    return false;
  }
  if (prev.token.type == TokenType_Identifier || prev.token.type == TokenType_Literal) {
    return true;
  }
  return IsCloseBracket(prev);
}

// Unary operators bind tight (no space after); a `-`/`!`/`~` is unary when
// nothing value-like precedes it. Evaluated per token against its LEFT
// neighbor at scan time (Engine::unaryFlags_) so both the leading and the
// trailing separator decision see the same verdict.
bool IsUnaryCandidate(const FormatToken &tok) {
  if (tok.token.type != TokenType_Operator) {
    return false;
  }
  switch (tok.token.data.op) {
    case OpId_Sub:
    case OpId_LogicalNot:
    case OpId_Tilde:
      return true;
    default:
      return false;
  }
}

// The engine: walks the token stream, tracks brace depth and bracket
// context, and writes normalized text. `rangeStartLine`/`rangeEndLine`
// restrict EMITTED lines (0 = emit everything); tokens outside the range
// still participate in state so indentation stays correct.
class Engine {
 public:
  Engine(const std::string &text, const std::vector<FormatToken> &tokens) : lines_(text), tokens_(tokens) {}

  std::string Run(int rangeStartLine, int rangeEndLine) {
    rangeStart_ = rangeStartLine;
    rangeEnd_ = rangeEndLine;
    unaryFlags_.assign(tokens_.size(), 0);
    for (size_t i = 0; i < tokens_.size(); ++i) {
      if (!IsUnaryCandidate(tokens_[i])) {
        continue;
      }
      // Unary iff nothing value-like precedes: line start, an operator, an
      // open bracket or a keyword header (return/if/...) all make it unary.
      if (i == 0) {
        unaryFlags_[i] = 1;
        continue;
      }
      const FormatToken &prev = tokens_[i - 1];
      if (prev.token.type == TokenType_Identifier || prev.token.type == TokenType_Literal || IsCloseBracket(prev)) {
        unaryFlags_[i] = 0;
      } else {
        unaryFlags_[i] = 1;
      }
    }
    for (size_t i = 0; i < tokens_.size(); ++i) {
      const FormatToken &cur = tokens_[i];
      const FormatToken *prev = i > 0 ? &tokens_[i - 1] : nullptr;
      Step(prev, cur, i);
    }
    if (!out_.empty() && out_.back() != '\n') {
      out_ += '\n';
    }
    return std::move(out_);
  }

 private:
  bool InRange(int line1based) const {
    if (rangeStart_ == 0) {
      return true;
    }
    return line1based >= rangeStart_ && line1based <= rangeEnd_;
  }

  void EmitRaw(const std::string &s) {
    if (!emitting_) {
      return;
    }
    out_ += s;
    if (!s.empty() && s.back() == '\n') {
      lineHasContent_ = false;
    } else {
      lineHasContent_ = true;
    }
  }

  void EmitNewline() {
    if (!emitting_) {
      return;
    }
    if (!out_.empty() && out_.back() != '\n') {
      out_ += '\n';
    }
    lineHasContent_ = false;
  }

  void EmitBlankLines(int count) {
    for (int i = 0; i < count; ++i) {
      EmitRaw("\n");
    }
  }

  void EmitIndent() {
    if (!emitting_) {
      return;
    }
    out_ += std::string(static_cast<size_t>(depth_) * 4, ' ');
    lineHasContent_ = depth_ > 0;
  }

  void Step(const FormatToken *prev, const FormatToken &cur, size_t curIdx) {
    const bool prevExists = prev != nullptr;
    const int curLine = cur.token.lineStart;
    emitting_ = InRange(curLine);

    // Source newline structure between prev and cur.
    int sourceLineRun = 0;
    if (prevExists) {
      // Relative to the LAST line the previous token occupies: a
      // multi-line token (block comment) already covers its lines.
      sourceLineRun = cur.token.lineStart - prev->token.lineEnd;
    }

    bool atLineStart = !lineHasContent_ && (out_.empty() || out_.back() == '\n');

    if (!prevExists) {
      EmitIndent();
      EmitRaw(cur.text);
      UpdateState(cur, true);
      return;
    }

    // --- `}` handling: dedent to its own line for multi-line blocks ------
    if (IsCloseBracket(cur) && cur.token.data.sp == SpId_RightBrace) {
      if (blockBroke_.empty()) {
        // Unbalanced (recovery leftovers): treat as a plain token.
      } else if (blockBroke_.back()) {
        EmitNewline();
        --depth_;
        EmitIndent();
        EmitRaw(cur.text);
        UpdateState(cur, false);
        return;
      } else {
        // Inline block close: `{ ... }` stays on one line.
        EmitRaw(" ");
        EmitRaw(cur.text);
        UpdateState(cur, false);
        return;
      }
    }

    // --- forced/sourced line breaks --------------------------------------
    bool wantNewline = false;
    // A line run of N means N newlines: one ending the previous line plus
    // N-1 blank lines.
    int blanks = sourceLineRun > 0 ? sourceLineRun : 0;
    if (sourceLineRun > 0) {
      wantNewline = true;
    }
    // `}` followed by else/elif stays on the same line.
    if (wantNewline && prevExists && IsCloseBracket(*prev) && prev->token.data.sp == SpId_RightBrace &&
        IsElseLike(cur)) {
      wantNewline = false;
      blanks = 0;
    }

    if (wantNewline) {
      // Leading structure: the first emitted token of a range starts its
      // own output (no leading newline/blank from the out-of-range lines).
      if (!out_.empty()) {
        if (blanks > 0) {
          EmitBlankLines(blanks);
        }
        EmitNewline();
      }
      EmitIndent();
      EmitRaw(cur.text);
      UpdateState(cur, true);
      return;
    }

    // --- same-line spacing ------------------------------------------------
    // Blank lines cannot appear mid-line; decide the separator.
    if (lineHasContent_ || atLineStart == false) {
      // fall through to separator decision below
    }
    std::string sep = Separator(prev, cur, curIdx);
    if (atLineStart && sep == " ") {
      // First token on a line never gets a leading space.
      sep = "";
    }
    EmitRaw(sep);
    EmitRaw(cur.text);
    UpdateState(cur, sep.empty());
  }

  // Decide the separator between two same-line tokens.
  std::string Separator(const FormatToken *prev, const FormatToken &cur, size_t curIdx) {
    // No space BEFORE these.
    if (cur.token.type == TokenType_Separator) {
      const SpId sp = cur.token.data.sp;
      if (sp == SpId_Comma || sp == SpId_Semicolon || sp == SpId_Dot) {
        return "";
      }
      if ((sp == SpId_RightParenthesis || sp == SpId_RightBracket || sp == SpId_RightBrace) && !IsUnaryBind(cur)) {
        return "";
      }
      if (sp == SpId_LeftParenthesis || sp == SpId_LeftBracket) {
        if (OpensCall(*prev, cur)) {
          return "";
        }
        if (prev->token.type == TokenType_Operator || IsOpenBracket(*prev)) {
          return "";
        }
        return " ";
      }
      if (sp == SpId_LeftBrace) {
        return " ";  // `{` stays on the header line, spaced
      }
    }
    // No space AFTER these was handled by the caller passing prev; here we
    // only decide what goes BEFORE cur.
    if (prev->token.type == TokenType_Separator) {
      const SpId psp = prev->token.data.sp;
      if (psp == SpId_LeftParenthesis || psp == SpId_LeftBracket || psp == SpId_Dot) {
        return "";
      }
      if (psp == SpId_Comma || psp == SpId_Semicolon) {
        return " ";
      }
      if (psp == SpId_Colon) {
        // After a slice colon (innermost open bracket is `[`) the bound is
        // compact; annotations and ternaries stay spaced.
        if (!brackets_.empty() && brackets_.back() == SpId_LeftBracket) {
          return "";
        }
        return " ";
      }
    }
    if (prev->token.type == TokenType_Operator && unaryFlags_[curIdx - 1] != 0) {
      // prev is unary: binds tight to its operand.
      return "";
    }
    if (cur.token.type == TokenType_Operator) {
      if (unaryFlags_[curIdx] != 0) {
        // Unary cur: tight after an open bracket, spaced after an
        // assignment (`x = -1`).
        if (IsOpenBracket(*prev)) {
          return "";
        }
        return " ";
      }
      return " ";  // binary operators are spaced
    }
    if (cur.token.type == TokenType_Comment) {
      return " ";  // trailing comment: one space
    }
    if (cur.token.type == TokenType_Separator && cur.token.data.sp == SpId_Colon) {
      // Slice colon (innermost open bracket is `[`): compact. Everything
      // else (annotation, ternary, dict): spaced.
      if (!brackets_.empty() && brackets_.back() == SpId_LeftBracket) {
        return "";
      }
      return " ";
    }
    return " ";
  }

  bool IsUnaryBind(const FormatToken &) const { return false; }

  void UpdateState(const FormatToken &cur, bool tokenStartsLine) {
    (void)tokenStartsLine;
    if (cur.token.type == TokenType_Separator) {
      const SpId sp = cur.token.data.sp;
      if (sp == SpId_LeftBrace) {
        blockBroke_.push_back(false);
        // Break after `{` iff the source puts the next token on a later
        // line (single-line blocks stay single-line). Depth bookkeeping
        // only -- the next token's own newline handling emits the break.
        const FormatToken *next = NextOf(cur);
        if (next != nullptr && next->token.lineStart > cur.token.lineStart) {
          blockBroke_.back() = true;
          ++depth_;
        }
      } else if (sp == SpId_RightBrace) {
        if (!blockBroke_.empty()) {
          blockBroke_.pop_back();
        }
      } else if (sp == SpId_LeftParenthesis || sp == SpId_LeftBracket) {
        brackets_.push_back(sp);
      } else if (sp == SpId_RightParenthesis || sp == SpId_RightBracket) {
        if (!brackets_.empty()) {
          brackets_.pop_back();
        }
      }
    }
  }

  const FormatToken *NextOf(const FormatToken &cur) {
    for (size_t i = 0; i + 1 < tokens_.size(); ++i) {
      if (&tokens_[i] == &cur) {
        return &tokens_[i + 1];
      }
    }
    return nullptr;
  }

  frontend::LineTable lines_;
  const std::vector<FormatToken> &tokens_;
  std::string out_;
  int depth_ = 0;
  bool lineHasContent_ = false;
  bool emitting_ = true;
  int rangeStart_ = 0;
  int rangeEnd_ = 0;
  std::vector<SpId> brackets_;
  std::vector<bool> blockBroke_;
  std::vector<char> unaryFlags_;
};

}  // namespace

bool LexForFormat(const std::string &text, const std::string &name, std::vector<FormatToken> *out, std::string *err) {
  frontend::DiagnosticSink sink;
  frontend::FrontendDiagGuard guard(&sink);
  lexer::Lexer lex(text.c_str(), name);
  lex.SetKeepFStringRaw(true);
  try {
    (void)lex.Tokens();
  } catch (const frontend::FrontendFatal &ex) {
    if (err != nullptr) {
      *err = ex.what();
    }
    return false;
  }
  const frontend::LineTable lines(text);
  for (const auto &tok : lex.Tokens()) {
    FormatToken ft;
    ft.token = tok;
    ft.text = SliceToken(text, lines, tok);
    out->push_back(std::move(ft));
  }
  return true;
}

std::string FormatDocument(const std::string &text, const std::vector<FormatToken> &tokens) {
  Engine engine(text, tokens);
  return engine.Run(0, 0);
}

std::string FormatLineRange(const std::string &text, const std::vector<FormatToken> &tokens, int startLine,
                            int endLine) {
  Engine engine(text, tokens);
  return engine.Run(startLine, endLine);
}

}  // namespace lsp
}  // namespace lang
