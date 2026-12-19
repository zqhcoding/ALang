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

#include <iomanip>
#include <stdexcept>

#include "common/common.h"
#include "common/diagnostic.h"
#include "common/env_limits.h"
#include "parser/ast_node.h"
#include "parser/ast_visitor.h"
#include "parser/expr.h"
#include "parser/parser.h"
#include "parser/stmt.h"
#include <unordered_set>

namespace lang {
namespace parser {
Parser::Parser(const std::string &filename, bool skipPoolClear)
    : selfManagedLexer_{true}, skipPoolClear_{skipPoolClear} {
  // AL_PARSE_DEPTH: parser nesting depth; shared strict resolver.
  maxNestingDepth_ = static_cast<int>(ResolveEnvLimit("AL_PARSE_DEPTH", kDefaultMaxNestingDepth));
  lexer_ = new Lexer(filename);
}

Parser::Parser(Lexer *lexer, bool skipPoolClear)
    : lexer_{lexer}, selfManagedLexer_{false}, skipPoolClear_{skipPoolClear} {
  // AL_PARSE_DEPTH: parser nesting depth; shared strict resolver.
  maxNestingDepth_ = static_cast<int>(ResolveEnvLimit("AL_PARSE_DEPTH", kDefaultMaxNestingDepth));
}

Parser::~Parser() {
  if (!skipPoolClear_) {
    ClearExprPool();
    ClearStmtPool();
  }
  if (selfManagedLexer_) {
    delete lexer_;
    lexer_ = nullptr;
  }
  LOG_D << "Call ~Parser";
}

// Clean depth-limit error at the current token, mirroring the parser's
// exit-vs-throw policy for other fatal parse errors.
void Parser::ReportNestingTooDeep() {
  std::stringstream ss;
  ss << "expression or statement nesting too deep (limit " << maxNestingDepth_ << ")";
  FatalError(ss.str());
}

ExprPtr Parser::ParseExpr() {
  DepthGuard depthGuard{this, exprDepth_};
  // Ignore all comments.
  while (ExprPattern::PrimaryPattern::MatchComment(CurrentToken())) {
#ifdef DEBUG
    std::stringstream ss;
    ss << "notice: ignored comment: " + CurrentToken()->name;
    ReportError(ss.str());
#endif
    RemoveToken();
  }
  ExprPtr left = ParseTernary();
  // Guiding diagnostic: a bare and/or following a complete
  // expression is a Python-style mistake; the statement-level parser would
  // otherwise derail into an unrelated "expected '{'" error.
  if (left != nullptr && CurrentToken() != nullptr && CurrentToken()->type == TokenType_Identifier) {
    const std::string &tokName = CurrentToken()->name;
    if (tokName == "and" || tokName == "or") {
      std::stringstream ss;
      ss << "'" << tokName << "' is not an operator; use '" << (tokName == "and" ? "&&" : "||") << "'";
      FatalError(CurrentToken(), ss.str());
    }
  }
  // Guiding diagnostic: a bare 'lambda' leading an anonymous function is a
  // Python-style mistake; ALang anonymous functions use the 'function' form.
  if (left != nullptr && left->type == ExprType_Name && left->expr.Name.identifier != nullptr &&
      *left->expr.Name.identifier == "lambda") {
    FatalError(left, "anonymous functions use 'function(v) { ... }' -- ALang has no 'lambda' keyword");
  }
  return left;
}

// Ternary conditional (cond ? trueExpr : falseExpr). Sits below ParseExpr and
// above the logical-|| chain: lower precedence than every binary operator and
// the condition binds the tightest. Branches are full expressions, which makes
// nested ternaries right associative (a ? b : c ? d : e parses as
// a ? b : (c ? d : e)). Evaluation is lazy: only the selected branch runs, the
// compiler emits the same short-circuit jumps as && / ||.
ExprPtr Parser::ParseTernary() {
  ExprPtr condition = ParseLogical();
  if (condition == nullptr) {
    return nullptr;
  }
  SkipCommentTokens();
  if (!ExprPattern::TernaryPattern::MatchQuestion(CurrentToken())) {
    return condition;
  }
  TokenConstPtr question = GetToken();  // consume '?'
  ExprPtr trueExpr = ParseExpr();
  if (trueExpr == nullptr) {
    RejectDanglingOperator(question);
  }
  SkipCommentTokens();
  if (!ExprPattern::TernaryPattern::MatchColon(CurrentToken())) {
    std::stringstream ss;
    ss << "expected ':' in ternary conditional expression";
    FatalError(question, ss.str());
  }
  TokenConstPtr colon = GetToken();  // consume ':'
  ExprPtr falseExpr = ParseExpr();
  if (falseExpr == nullptr) {
    RejectDanglingOperator(colon);
  }
  return MakeTernaryExpr(condition, trueExpr, falseExpr);
}

ExprPtr Parser::ParseLogicalOr() {
  ExprPtr left = ParseLogicalAnd();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::LogicalPattern::MatchOr(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseLogicalAnd();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseLogicalAnd() {
  ExprPtr left = ParseBitwiseOr();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::LogicalPattern::MatchAnd(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseBitwiseOr();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseBitwiseOr() {
  ExprPtr left = ParseBitwiseXor();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::BitwiseOrPattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseBitwiseXor();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseBitwiseXor() {
  ExprPtr left = ParseBitwiseAnd();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::BitwiseXorPattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseBitwiseAnd();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseBitwiseAnd() {
  ExprPtr left = ParseComparison();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::BitwiseAndPattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseComparison();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseLogical() { return ParseLogicalOr(); }

ExprPtr Parser::ParseComparison() {
  ExprPtr left = ParseShift();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::ComparisonPattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseShift();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseShift() {
  ExprPtr left = ParseAdditive();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::ShiftPattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseAdditive();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseAdditive() {
  ExprPtr left = ParseMultiplicative();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::AdditivePattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseMultiplicative();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseMultiplicative() {
  ExprPtr left = ParseUnary();
  if (left == nullptr) {
    return nullptr;
  }
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::MultiplicativePattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr op = GetToken();
    ExprPtr right = ParseUnary();
    if (right == nullptr) {
      RejectDanglingOperator(op);
    }
    left = MakeBinaryExpr(op, left, right);
  }
  return left;
}

ExprPtr Parser::ParseUnary() {
  // Check for unary operators: - (minus) and not (LogicalNot)
  TokenConstPtr curTok = CurrentToken();
  if (curTok != nullptr && curTok->type == TokenType_Operator) {
    if (curTok->data.op == OpId_Sub || curTok->data.op == OpId_LogicalNot || curTok->data.op == OpId_Tilde) {
      // Count ONLY actual unary-operator nesting (-----5). ParseUnary also
      // serves as the plain-operand path, so a function-level guard here
      // would double-count every paren level (ParseExpr + ParseUnary) and
      // halve the effective nesting limit.
      DepthGuard depthGuard{this, exprDepth_};
      TokenConstPtr op = GetToken();   // consume operator
      ExprPtr operand = ParseUnary();  // recursive for nested unary
      if (operand == nullptr) {
        RejectDanglingOperator(op);
      }
      return MakeUnaryExpr(op, operand);
    }
  }
  return ParseCallAndAttribute();
}

ExprPtr Parser::ParseGroupedExpr() {
  // Parse (expr) grouping - must NOT be a function call context
  if (ExprPattern::CallPattern::MatchStart(CurrentToken())) {
    size_t savedPos = TokenPos();
    RemoveToken();  // consume (

    // Check if this looks like a grouped expression vs function call
    // Grouped: (expr) with single expression and no comma
    // Function call: determined by caller, not here

    ExprPtr expr = ParseExpr();
    if (expr == nullptr) {
      // Empty () - not valid for grouping
      SetTokenPos(savedPos);
      return nullptr;
    }

    // Check for comma - if present, it's a tuple/multi-element, not grouping
    if (ExprPattern::CallPattern::MatchSplit(CurrentToken())) {
      // Multiple elements - restore position, let caller handle as call args
      SetTokenPos(savedPos);
      return nullptr;
    }

    // Check for closing )
    if (!ExprPattern::CallPattern::MatchEnd(CurrentToken())) {
      SetTokenPos(savedPos);
      return nullptr;
    }

    RemoveToken();  // consume )
    LOG_D << "Parsed grouped expression: (expr)";
    return expr;  // Return the inner expression directly (unwrap grouping)
  }
  return nullptr;
}

ExprPtr Parser::ParseCallAndAttribute() {
  SkipCommentTokens();
  // Try co expression: co func(args)
  if (ExprPattern::PrimaryPattern::MatchKeywordCo(CurrentToken())) {
    return ParseCo();
  }
  // Try grouped expression first: (expr)
  ExprPtr expr = ParseGroupedExpr();
  if (expr == nullptr) {
    // Try identifier (for names, calls, attributes)
    expr = ParseIdentifier();
    if (expr == nullptr) {
      expr = ParseDict();
      if (expr == nullptr) {
        expr = ParseList(true);
        if (expr == nullptr) {
          expr = ParsePrimary();
        }
      }
    }
  }
  if (expr == nullptr) {
    return nullptr;
  }
  // Start parse call and attribute combination. This suffix loop also applies
  // to literals (e.g. "abc".upper(), [10,20,30][1], {"k":1}["k"]) so they can
  // be method/attribute/index/slice receivers just like identifiers. The loop
  // keeps consuming whichever suffix matches next (call, subscript, slice,
  // attribute) until none does, so a callable stored behind a subscript or
  // attribute parses as a direct call: arr[0](), d["k"](21), obj.get(1)().
  // Exiting on the first attribute miss would strand the '(' token with the
  // generic "can not handle token" error.
  ExprPtr call = expr;
  for (EVER) {
    SkipCommentTokens();
    const ExprPtr before = call;
    call = ParseCall(call);
    call = ParseSubscript(call);
    call = ParseAttribute(call);
    if (call == before) {
      return call;
    }
  }
}

// Return input as output if not match any token.
ExprPtr Parser::ParseSubscript(ExprPtr entity) {
  if (entity == nullptr) {
    return nullptr;
  }
  // Check for subscript or slice syntax: entity[index] or entity[start:end[:step]]
  ExprPtr sub = entity;
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::SubscriptPattern::Match(CurrentToken())) {
      break;
    }
    TokenConstPtr curTok = CurrentToken();
    if (curTok != nullptr && curTok->type == TokenType_Separator && curTok->data.sp == SpId_LeftBracket) {
      int bracketCol = curTok->columnStart;
      RemoveToken();  // consume '['

      // Determine if this is a slice (contains ':') or subscript
      // Slice: [:], [:end], [start:], [start:end], [start:end:step],
      //        [::step], [:end:step], [start::step], [::]
      // Subscript: [index]
      ExprPtr start = nullptr;
      ExprPtr end = nullptr;
      ExprPtr step = nullptr;

      // Check if first token after '[' is ':' → slice with omitted start
      TokenConstPtr peekTok = CurrentToken();
      if (peekTok != nullptr && peekTok->type == TokenType_Separator && peekTok->data.sp == SpId_Colon) {
        RemoveToken();  // consume first ':'
      } else {
        // Parse expression for either start of slice or single index
        ExprPtr expr = ParseExpr();
        if (expr == nullptr) {
          FatalError("expected expression after '['");
        }

        // Check if next token is ':' → this is a slice
        TokenConstPtr afterExprTok = CurrentToken();
        if (afterExprTok != nullptr && afterExprTok->type == TokenType_Separator &&
            afterExprTok->data.sp == SpId_Colon) {
          start = expr;
          RemoveToken();  // consume first ':'
        } else {
          // No ':' found → subscript: entity[index]
          if (afterExprTok == nullptr || afterExprTok->type != TokenType_Separator ||
              afterExprTok->data.sp != SpId_RightBracket) {
            RejectUnterminatedSubscript();
          }
          RemoveToken();  // consume ']'
          sub = MakeSubscriptExpr(sub, expr, bracketCol);
          continue;
        }
      }

      // Now inside slice path, past first ':'
      // Parse end expression or check for second ':' or ']'
      TokenConstPtr afterColonTok = CurrentToken();
      if (afterColonTok != nullptr && afterColonTok->type == TokenType_Separator &&
          afterColonTok->data.sp == SpId_Colon) {
        // Second ':' immediately → end is omitted, parse step
        // e.g., [start::step] or [::step]
        RemoveToken();  // consume second ':'
        TokenConstPtr afterSecondColonTok = CurrentToken();
        if (afterSecondColonTok != nullptr && afterSecondColonTok->type == TokenType_Separator &&
            afterSecondColonTok->data.sp == SpId_RightBracket) {
          // [start::] or [::] → step also omitted
          RemoveToken();  // consume ']'
          sub = MakeSliceExpr(sub, start, nullptr, nullptr, bracketCol);
        } else {
          // Parse step expression
          step = ParseExpr();
          if (step == nullptr) {
            RejectUnterminatedSubscript();
          }
          TokenConstPtr stepBracketTok = CurrentToken();
          if (stepBracketTok == nullptr || stepBracketTok->type != TokenType_Separator ||
              stepBracketTok->data.sp != SpId_RightBracket) {
            RejectUnterminatedSubscript();
          }
          RemoveToken();  // consume ']'
          sub = MakeSliceExpr(sub, start, nullptr, step, bracketCol);
        }
      } else if (afterColonTok != nullptr && afterColonTok->type == TokenType_Separator &&
                 afterColonTok->data.sp == SpId_RightBracket) {
        // end is omitted, no step: [start:] or [:]
        RemoveToken();  // consume ']'
        sub = MakeSliceExpr(sub, start, nullptr, nullptr, bracketCol);
      } else {
        // Parse end expression
        end = ParseExpr();
        if (end == nullptr) {
          RejectUnterminatedSubscript();
        }
        // Check for second ':' (step) or ']'
        TokenConstPtr afterEndTok = CurrentToken();
        if (afterEndTok != nullptr && afterEndTok->type == TokenType_Separator && afterEndTok->data.sp == SpId_Colon) {
          // Second ':' → parse step
          RemoveToken();  // consume second ':'
          TokenConstPtr afterSecondColonTok = CurrentToken();
          if (afterSecondColonTok != nullptr && afterSecondColonTok->type == TokenType_Separator &&
              afterSecondColonTok->data.sp == SpId_RightBracket) {
            // [start:end:] → step omitted (default 1)
            RemoveToken();  // consume ']'
            sub = MakeSliceExpr(sub, start, end, nullptr, bracketCol);
          } else {
            step = ParseExpr();
            if (step == nullptr) {
              RejectUnterminatedSubscript();
            }
            TokenConstPtr stepBracketTok = CurrentToken();
            if (stepBracketTok == nullptr || stepBracketTok->type != TokenType_Separator ||
                stepBracketTok->data.sp != SpId_RightBracket) {
              RejectUnterminatedSubscript();
            }
            RemoveToken();  // consume ']'
            sub = MakeSliceExpr(sub, start, end, step, bracketCol);
          }
        } else if (afterEndTok != nullptr && afterEndTok->type == TokenType_Separator &&
                   afterEndTok->data.sp == SpId_RightBracket) {
          // No step: [start:end]
          RemoveToken();  // consume ']'
          sub = MakeSliceExpr(sub, start, end, nullptr, bracketCol);
        } else {
          RejectUnterminatedSubscript();
        }
      }
    } else {
      break;
    }
  }
  return sub;
}

// Return input as output if not match any token.
ExprPtr Parser::ParseAttribute(ExprPtr entity) {
  if (entity == nullptr) {
    return nullptr;
  }
  ExprPtr attr = entity;
  for (EVER) {
    SkipCommentTokens();
    if (!ExprPattern::AttributePattern::Match(CurrentToken())) {
      break;
    }
    RemoveToken();  // .
    ExprPtr id = ParseIdentifier();
    if (id == nullptr) {
      if (errorRecovery_) {
        // Editor parse: a document under edit is full of dangling member
        // accesses (`return this.` mid-typing). Keep the parse alive so the
        // enclosing scopes keep their row spans: return the entity
        // unchanged, record the diagnostic the compile path would raise as
        // a fatal, and let the next token start the next statement.
        TokenConstPtr tok = Finish() ? PreviousToken() : CurrentToken();
        if (tok != nullptr) {
          int len = (tok->columnEnd > tok->columnStart) ? (tok->columnEnd - tok->columnStart) : 1;
          frontend::RecordFrontendDiag(filename(), tok->lineStart, tok->columnStart, len,
                                       "expected identifier after '.'");
        }
        break;
      }
      // The '.' head is committed: silently accepting made the parser
      // re-report the same error, compile the partial attribute chain and
      // run it (undefined-symbol noise at runtime, and the broken module
      // even reached the bytecode cache).
      FatalError("expected identifier after '.'");
    }
    attr = MakeAttributeExpr(attr, id);
  }
  return attr;
}

ExprPtr Parser::ParseCall(ExprPtr func) {
  if (func == nullptr) {
    return nullptr;
  }
  // If continuous call. such as [func](args)...(args)

  // All call arguments (including keyword args like a=1) are handled by ParseCallArgs().
  // Class initializer handling (Point(x=1, y=2)) is resolved at compile time, not at parse time.
  // The parser no longer has a separate initializer mode — keyword arg pairs use ExprType_KwPair.

  for (EVER) {
    ExprPtr args = ParseCallArgs();
    if (args == nullptr) {
      return func;
    }
    func = MakeCallExpr(func, args);
  }
}

ExprPtr Parser::ParseCallArgs() {
  // Parse function call arguments using () syntax
  // Supports keyword arguments: foo(1, b=2, c=3)
  // Keyword args must come after all positional args
  if (ExprPattern::CallPattern::Match(CurrentToken())) {
    Exprs elements;
    if (ExprPattern::CallPattern::MatchStart(CurrentToken())) {
      // Newline guard: the lexer emits no line tokens and statements are
      // newline-separated, so a '(' that starts on a later line than the
      // previous meaningful token begins a NEW statement (a call statement
      // followed by a parenthesized expression, an array literal, ...), never
      // a chained call or an argument group of the current expression.
      int prevMeaningfulLine = 0;
      for (size_t p = tokenPos_; p > 0;) {
        --p;
        TokenConstPtr prev = &lexer_->Tokens()[p];
        if (prev != nullptr && !ExprPattern::PrimaryPattern::MatchComment(prev)) {
          prevMeaningfulLine = prev->lineStart;
          break;
        }
      }
      TokenConstPtr openTok = CurrentToken();
      if (prevMeaningfulLine != 0 && openTok != nullptr && openTok->lineStart != prevMeaningfulLine) {
        return nullptr;
      }
      TokenConstPtr start = GetToken();  // (
      ExprPtr expr = ParseExpr();
      if (expr != nullptr) {  // Not empty args.
        bool seenKeyword = false;
        std::unordered_set<std::string> seenKeywordNames;

        // Check if first arg is a keyword arg (name=value)
        // Directly check for Name followed by = since ParseExpr() treats
        // OpId_Assign as a statement-level construct, not as expression-level binary op.
        SkipCommentTokens();
        if (expr != nullptr && expr->type == ExprType_Name && CurrentToken() != nullptr &&
            CurrentToken()->type == TokenType_Operator && CurrentToken()->data.op == OpId_Assign) {
          const auto &kwName = *expr->expr.Name.identifier;
          if (seenKeywordNames.count(kwName)) {
            std::stringstream ss;
            ss << "duplicate keyword argument '" << kwName << "'";
            ReportError(ss.str());
          }
          seenKeywordNames.insert(kwName);
          GetToken();  // consume =
          ExprPtr valExpr = ParseExpr();
          if (valExpr == nullptr) {
            std::stringstream ss;
            ss << "warning: expected value after '=' in keyword argument";
            FatalError(ss.str());
          }
          // Transform into ExprType_KwPair node (name=value keyword arg)
          ExprPtr pairExpr = MakeKwPairExpr(expr, valExpr);
          elements.emplace_back(pairExpr);
          RejectCallArgAnnotation();
          seenKeyword = true;
        } else {
          elements.emplace_back(expr);
          RejectCallArgAnnotation();
        }

        for (EVER) {
          SkipCommentTokens();
          if (ExprPattern::CallPattern::MatchEnd(CurrentToken())) {
            break;
          }
          // Comma is optional between keyword args (initializer-style), required between positional args
          if (ExprPattern::CallPattern::MatchSplit(CurrentToken())) {
            RemoveToken();  // ,
          } else if (!seenKeyword) {
            // No comma, no keyword continuation, no closing paren: the call
            // is unterminated. This used to break out of the arg loop
            // silently and ParseCall returned the bare callee - the call,
            // its arguments and all side effects vanished (statement
            // position) or the bare callee itself got assigned (assignment
            // position), with zero diagnostics; a trailing // or # comment
            // swallowing the ')' is the natural typo. List/dict literals
            // already fail loudly on the same shape - align the call form.
            std::stringstream ss;
            ss << "warning: unterminated call, expected ')'. unrecognized token: ";
            ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
            FatalError(ss.str());
          }
          expr = ParseExpr();
          if (expr != nullptr) {
            // Check for keyword arg pattern (name = value)
            // Directly check for Name followed by = since ParseExpr() treats
            // OpId_Assign as a statement-level construct.
            SkipCommentTokens();
            if (expr->type == ExprType_Name && CurrentToken() != nullptr &&
                CurrentToken()->type == TokenType_Operator && CurrentToken()->data.op == OpId_Assign) {
              const auto &kwName = *expr->expr.Name.identifier;
              if (seenKeywordNames.count(kwName)) {
                std::stringstream ss;
                ss << "duplicate keyword argument '" << kwName << "'";
                FatalError(ss.str());
              }
              seenKeywordNames.insert(kwName);
              seenKeyword = true;
              GetToken();  // consume =
              ExprPtr valExpr = ParseExpr();
              if (valExpr == nullptr) {
                std::stringstream ss;
                ss << "warning: expected value after '=' in keyword argument";
                FatalError(ss.str());
              }
              ExprPtr pairExpr = MakeKwPairExpr(expr, valExpr);
              elements.emplace_back(pairExpr);
              RejectCallArgAnnotation();
            } else {
              // Positional arg after keyword arg is not allowed (a
              // compile error -- fatal exit must carry an
              // error-grade message, not a warning prefix).
              if (seenKeyword) {
                std::stringstream ss;
                ss << "positional argument cannot follow keyword argument";
                FatalError(ss.str());
              }
              elements.emplace_back(expr);
              RejectCallArgAnnotation();
            }
          } else {
            std::stringstream ss;
            ss << "warning: invalid call arguments. unexpected token: ";
            ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
            FatalError(ss.str());
          }
        }
      }
      if (ExprPattern::CallPattern::MatchEnd(CurrentToken())) {
        TokenConstPtr end = GetToken();  // )
        return MakeListExpr(start, end, elements);
      }
      // Argument list started but never closed (e.g. 'foo(' immediately
      // followed by a token ParseExpr cannot start from) - fail loudly with
      // the same diagnosis as the mid-list case instead of silently
      // degrading the callee to a bare name expression.
      std::stringstream ss;
      ss << "warning: unterminated call, expected ')'. unrecognized token: ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
  }
  return nullptr;
}

ExprPtr Parser::ParseList(bool allowGrouping) {
  if (ExprPattern::ListPattern::Match(CurrentToken())) {
    Exprs elements;
    if (ExprPattern::ListPattern::MatchStart(CurrentToken())) {
      TokenConstPtr start = GetToken();  // [
      ExprPtr expr = ParseExpr();
      if (expr != nullptr) {  // Not empty list.
        // The first element.
        (void)elements.emplace_back(expr);

        for (EVER) {
          SkipCommentTokens();
          if (!ExprPattern::ListPattern::MatchSplit(CurrentToken())) {
            break;
          }
          RemoveToken();  // ,
          // The middle and last elements.
          expr = ParseExpr();
          if (expr != nullptr) {
            (void)elements.emplace_back(expr);
          } else {  // Abnormal list expression.
            std::stringstream ss;
            ss << "warning: invalid list. unexpected token: ";
            ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
            FatalError(ss.str());
          }
        }
      }
      if (ExprPattern::ListPattern::MatchEnd(CurrentToken())) {
        TokenConstPtr end = GetToken();  // ]
        // [expr] is always a single-element list, not expression grouping.
        return MakeListExpr(start, end, elements);
      } else {  // Abnormal group expression.
        std::stringstream ss;
        ss << "warning: invalid list ending. unrecognized token: ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
    }
  }
  return nullptr;
}

ExprPtr Parser::ParseDict() {
  // Check if current token is { (dict literal start)
  TokenConstPtr curTok = CurrentToken();
  if (curTok == nullptr || curTok->type != TokenType_Separator || curTok->data.sp != SpId_LeftBrace) {
    return nullptr;
  }

  // Save position for backtracking if not a dict
  size_t savedPos = TokenPos();
  TokenConstPtr start = GetToken();  // consume {

  // Check for empty dict: {}
  TokenConstPtr nextTok = CurrentToken();
  if (nextTok != nullptr && nextTok->type == TokenType_Separator && nextTok->data.sp == SpId_RightBrace) {
    TokenConstPtr end = GetToken();  // consume }
    Exprs keys, values;              // empty
    return MakeDictExpr(start, end, keys, values);
  }

  // Try parsing first key expression (the glued-suffix spelling first: the
  // lexer cannot tell the dict's key-value colon from the conversion-spelling
  // colon, so the pair parser splits it)
  ExprPtr firstKey = nullptr;
  ExprPtr firstValue = nullptr;
  if (!TryParseGluedDictPair(firstKey, firstValue)) {
    firstKey = ParseExpr();
    if (firstKey == nullptr) {
      // Not a dict (could be a code block)
      SetTokenPos(savedPos);
      return nullptr;
    }
  }

  // Check if next token after key is : (dict key-value separator)
  TokenConstPtr colonTok = CurrentToken();
  bool gluedPair = firstValue != nullptr;
  if (!gluedPair && (colonTok == nullptr || colonTok->type != TokenType_Separator || colonTok->data.sp != SpId_Colon)) {
    // No colon — this is a set literal {expr, expr, ...}
    Exprs elements;
    elements.emplace_back(firstKey);

    // Parse remaining comma-separated elements
    while (!Finish() && CurrentToken()->type == TokenType_Separator && CurrentToken()->data.sp == SpId_Comma) {
      RemoveToken();  // consume ,
      ExprPtr elem = ParseExpr();
      if (elem == nullptr) {
        std::stringstream ss;
        ss << "warning: invalid set literal, expected element after ',' ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      elements.emplace_back(elem);
    }

    // Expect }
    TokenConstPtr endTok = CurrentToken();
    if (endTok == nullptr || endTok->type != TokenType_Separator || endTok->data.sp != SpId_RightBrace) {
      // Not a valid set literal — backtrack (could be a code block)
      SetTokenPos(savedPos);
      return nullptr;
    }

    TokenConstPtr end = GetToken();  // consume }
    return MakeSetExpr(start, end, elements);
  }

  // This is a dict literal. Consume : and parse value (the glued pair already
  // carries its value expression)
  if (!gluedPair) {
    RemoveToken();  // consume :
    firstValue = ParseExpr();
  }
  if (firstValue == nullptr) {
    std::stringstream ss;
    ss << "warning: invalid dict literal, expected value after ':' ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }

  Exprs keys;
  Exprs values;
  keys.emplace_back(firstKey);
  values.emplace_back(firstValue);

  // Parse remaining key: value pairs
  while (!Finish() && CurrentToken()->type == TokenType_Separator && CurrentToken()->data.sp == SpId_Comma) {
    RemoveToken();  // consume ,
    ExprPtr key = nullptr;
    ExprPtr val = nullptr;
    if (TryParseGluedDictPair(key, val)) {
      keys.emplace_back(key);
      values.emplace_back(val);
      continue;
    }
    key = ParseExpr();
    if (key == nullptr) {
      std::stringstream ss;
      ss << "warning: invalid dict literal, expected key after ',' ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    colonTok = CurrentToken();
    if (colonTok == nullptr || colonTok->type != TokenType_Separator || colonTok->data.sp != SpId_Colon) {
      std::stringstream ss;
      ss << "warning: invalid dict literal, expected ':' after key ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // consume :
    val = ParseExpr();
    if (val == nullptr) {
      std::stringstream ss;
      ss << "warning: invalid dict literal, expected value after ':' ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    keys.emplace_back(key);
    values.emplace_back(val);
  }

  // Expect }
  TokenConstPtr endTok = CurrentToken();
  if (endTok == nullptr || endTok->type != TokenType_Separator || endTok->data.sp != SpId_RightBrace) {
    std::stringstream ss;
    ss << "warning: invalid dict literal, expected '}' ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }

  TokenConstPtr end = GetToken();  // consume }
  return MakeDictExpr(start, end, keys, values);
}

bool Parser::TryParseGluedDictPair(ExprPtr &keyOut, ExprPtr &valueOut) {
  // A glued numeric suffix in dict-key position ("{1:int}") is the key-value
  // colon: the lexer cannot tell it apart from the conversion spelling
  // ("5:int"), so the token swallows the separator and the pair parse would
  // misread the entry as a set element. When the key token is a glued
  // literal and the next token ends the element (',' or '}'), the parser
  // splits the pair itself: the numeric part is the key and the suffix type
  // name is the value expression, matching the spaced spelling "{1 : int}".
  keyOut = nullptr;
  valueOut = nullptr;
  TokenConstPtr cur = CurrentToken();
  if (cur == nullptr || cur->type != TokenType_Literal || !cur->gluedTypeSuffix || cur->name.empty()) {
    return false;
  }
  TokenConstPtr next =
    CurrentToken() != nullptr && TokenPos() + 1 < lexer_->Tokens().size() ? &lexer_->Tokens()[TokenPos() + 1] : nullptr;
  if (next == nullptr || next->type != TokenType_Separator ||
      (next->data.sp != SpId_RightBrace && next->data.sp != SpId_Comma)) {
    return false;
  }
  // The suffix type name comes from the glued token's matched literal type
  // (the lexer recorded it in data.lt; the token span text is not a stable
  // source pointer).
  const char *suffix = ToStr(cur->data.lt);
  if (suffix == nullptr || *suffix == '\0') {
    return false;
  }
  // The key literal keeps the numeric part's own kind: a "1.5:str" key is a
  // float literal, not the suffix's kind.
  Token *keyTok = new Token(*cur);
  keyTok->gluedTypeSuffix = false;
  bool hasDotOrExp = keyTok->name.find('.') != std::string::npos || keyTok->name.find('e') != std::string::npos ||
                     keyTok->name.find('E') != std::string::npos;
  keyTok->data.lt = hasDotOrExp ? LiteralId_float : LiteralId_int;
  RemoveToken();  // consume the glued literal
  keyOut = MakeLiteralExpr(keyTok);
  valueOut = MakeNameExpr(suffix, cur->lineStart, cur->lineEnd);
  return true;
}

ExprPtr Parser::ParsePrimary() {
  while (!Finish() && ExprPattern::PrimaryPattern::Match(CurrentToken())) {
    ExprPtr expr = ParseIdentifier();
    if (expr != nullptr) {
      return expr;
    }
    expr = ParseLiteral();
    if (expr != nullptr) {
      return expr;
    }
    // Anonymous function literal: function(x) { ... } used as an expression.
    expr = ParseFunctionLiteralExpr();
    if (expr != nullptr) {
      return expr;
    }
    if (ExprPattern::PrimaryPattern::MatchKeyword(CurrentToken())) {
      return nullptr;
    }
  }
  LOG_D << LineString() << ", not match nothing, token: " << ToString(CurrentToken());
  return nullptr;
}

ExprPtr Parser::ParseIdentifier() {
  // Guiding diagnostic: and/or are not ALang operators and not
  // reserved keywords, but every appearance in an expression position is a
  // Python-style mistake - name the real problem instead of letting the
  // parse derail into an unrelated token error.
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Identifier) {
    const std::string &tokName = CurrentToken()->name;
    if (tokName == "and" || tokName == "or") {
      std::stringstream ss;
      ss << "'" << tokName << "' is not an operator; use '" << (tokName == "and" ? "&&" : "||") << "'";
      FatalError(CurrentToken(), ss.str());
    }
  }
  if (ExprPattern::PrimaryPattern::MatchIdentifier(CurrentToken())) {
    return MakeNameExpr(GetToken());
  }
  if (ExprPattern::PrimaryPattern::MatchKeywordThis(CurrentToken())) {
    auto *selfTok = CurrentToken();
    if (selfTok->name == "self") {
      ExprPtr expr = NewExpr();
      expr->type = ExprType_Name;
      expr->expr.Name.identifier = new std::string("this");
      expr->lineStart = selfTok->lineStart;
      expr->lineEnd = selfTok->lineEnd;
      expr->columnStart = selfTok->columnStart;
      expr->columnEnd = selfTok->columnEnd;
      RemoveToken();
      RETURN_AND_TRACE_EXPR_NODE(expr);
    }
    return MakeNameExpr(GetToken());
  }
  if (ExprPattern::PrimaryPattern::MatchKeywordVoid(CurrentToken())) {
    return MakeNameExpr(GetToken());
  }
  if (ExprPattern::PrimaryPattern::MatchKeywordOps(CurrentToken())) {
    return MakeNameExpr(GetToken());
  }
  return nullptr;
}

ExprPtr Parser::ParseCo() {
  const size_t kwLineno = CurrentToken()->lineStart;
  const int kwColStart = CurrentToken()->columnStart;
  const int kwColEnd = CurrentToken()->columnEnd;
  RemoveToken();  // consume 'co'
  // Coroutine block: `co { body }` - desugar to `co (function() { body })()`.
  // The block runs as a zero-parameter coroutine and captures the enclosing
  // scope through the same upvalue machinery as anonymous function literals.
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
      CurrentToken()->data.sp == SpId_LeftBrace) {
    const TokenConstPtr braceStart = CurrentToken();
    RemoveToken();  // {
    Stmts stmts;
    (void)ParseStmts(&stmts);  // Not check result.
    if (!StmtPattern::FunctionPattern::MatchBodyEnd(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid co block, expected '}': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    const TokenConstPtr braceEnd = CurrentToken();
    RemoveToken();  // }
    StmtPtr funcStmt = MakeFunctionStmt(nullptr, Stmts(), stmts, nullptr, /*isAnonymous=*/true, kwLineno, kwColStart,
                                        kwColEnd, braceEnd);
    ExprPtr anon = MakeAnonFuncExpr(funcStmt);
    Exprs emptyArgs;
    ExprPtr args = MakeListExpr(braceStart, braceEnd, emptyArgs);
    ExprPtr call = MakeCallExpr(anon, args);
    return MakeCoExpr(call);
  }
  // Bare anonymous coroutine: `co function() { body }` - the literal is
  // launched immediately, same desugaring as the block form above
  // (`co (function() { body })()`). A call tail keeps its arguments and
  // chained calls (`co function(v) { return v + 1 }(41)`), parsed by the
  // ordinary call machinery. The lookahead keeps named defs (`co function
  // Name()` is a def, not a call) on the normal error path.
  if (CurrentToken() != nullptr && StmtPattern::FunctionPattern::Match(CurrentToken()) &&
      TokenPos() + 1 < lexer_->Tokens().size() && lexer_->Tokens()[TokenPos() + 1].type == TokenType_Separator &&
      lexer_->Tokens()[TokenPos() + 1].data.sp == SpId_LeftParenthesis) {
    const TokenConstPtr litStart = CurrentToken();
    ExprPtr anon = ParseFunctionLiteralExpr();
    if (anon != nullptr) {
      const TokenConstPtr litEnd = PreviousToken();
      ExprPtr call = ParseCall(anon);
      if (call == anon) {
        // No call tail: launch the zero-parameter literal immediately.
        Exprs emptyArgs;
        ExprPtr args = MakeListExpr(litStart, litEnd, emptyArgs);
        call = MakeCallExpr(anon, args);
      }
      return MakeCoExpr(call);
    }
  }
  ExprPtr call = ParseCallAndAttribute();
  if (call == nullptr) {
    ReportError("expected function call after 'co'");
    return nullptr;
  }
  return MakeCoExpr(call);
}

ExprPtr Parser::ParseLiteral() {
  if (ExprPattern::PrimaryPattern::MatchLiteral(CurrentToken())) {
    return MakeLiteralExpr(GetToken());
  }
  return nullptr;
}

StmtPtr Parser::ParseStmtExpr() {
  ExprPtr value = ParseExpr();
  if (value == nullptr) {
    return nullptr;
  }
  return MakeExprStmt(value);
}

StmtPtr Parser::ParseTypeDecl() {
  size_t reservedTokenPos = TokenPos();
  ExprPtr name = ParseIdentifier();
  if (name == nullptr) {
    return nullptr;
  }
  // Check for type annotation (:)
  if (CurrentToken() == nullptr || CurrentToken()->type != TokenType_Separator ||
      CurrentToken()->data.sp != SpId_Colon) {
    SetTokenPos(reservedTokenPos);
    return nullptr;
  }
  RemoveToken();  // :
  ExprPtr typeName = ParseTypeExpr();
  if (typeName == nullptr) {
    // A non-type after ':' cannot back out into another statement shape
    // (the name + ':' head is committed), and building the decl statement
    // with a null type dereferences it - make this a hard positioned error
    // instead of a warning followed by a null-pointer crash.
    std::stringstream ss;
    ss << "invalid type declaration, expected type name after ':': ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  // Check that next token is not '=' (that would be an assignment with type annotation)
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Operator &&
      CurrentToken()->data.op == OpId_Assign) {
    SetTokenPos(reservedTokenPos);
    return nullptr;
  }
  // Check that next token is not ',' (that would be multi-assign with type annotations)
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
      CurrentToken()->data.sp == SpId_Comma) {
    SetTokenPos(reservedTokenPos);
    return nullptr;
  }
  return MakeTypeDeclStmt(name, typeName);
}

StmtPtr Parser::ParseAssign() {
  size_t reservedTokenPos = TokenPos();
  StmtPtr stmt = ParseStmtExpr();
  if (stmt == nullptr) {
    return nullptr;
  }
  ExprPtr firstTypeAnnotation = ParseTypeAnnotation();  // pre-assignment type: `a : int = 5`
  // Check for multi-assignment: a, b = expr  or  a : int, b : str = expr
  if (stmt->type == StmtType_Expr && stmt->stmt.Expr.value != nullptr && CurrentToken() != nullptr &&
      CurrentToken()->type == TokenType_Separator && CurrentToken()->data.sp == SpId_Comma) {
    // Multi-assignment detected
    std::vector<ExprConstPtr> targets;
    std::vector<ExprConstPtr> typeAnnotations;
    targets.push_back(stmt->stmt.Expr.value);
    typeAnnotations.push_back(firstTypeAnnotation);
    RemoveToken();  // consume first comma
    while (true) {
      StmtPtr nextStmt = ParseStmtExpr();
      if (nextStmt == nullptr || nextStmt->type != StmtType_Expr) {
        SetTokenPos(reservedTokenPos);
        return nullptr;
      }
      targets.push_back(nextStmt->stmt.Expr.value);
      ExprPtr ann = ParseTypeAnnotation();
      typeAnnotations.push_back(ann);
      if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
          CurrentToken()->data.sp == SpId_Comma) {
        RemoveToken();
      } else {
        break;
      }
    }
    // Expect =
    if (StmtPattern::AssignPattern::Match(CurrentToken())) {
      RemoveToken();  // =
      ExprConstPtr value = ParseExpr();
      if (value == nullptr) {
        // The multi-target head is committed (targets and '=' consumed): an
        // empty right-hand side is a hard syntax error, not a backtrack.
        // Silently unwinding here re-parsed the targets as standalone
        // statements and dropped the assignment without a diagnostic.
        RejectEmptyAssignRhs();
        SetTokenPos(reservedTokenPos);
        return nullptr;
      }
      size_t n = targets.size();
      ExprConstPtr *targetsArr = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * n);
      ExprConstPtr *annsArr = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * n);
      for (size_t i = 0; i < n; ++i) {
        targetsArr[i] = targets[i];
        annsArr[i] = typeAnnotations[i];
      }
      StmtPtr result = MakeMultiAssignStmt(targetsArr, annsArr, n, value);
      free(targetsArr);
      free(annsArr);
      return result;
    }
    SetTokenPos(reservedTokenPos);
    return nullptr;
  }
  // Single-target assignment
  if (StmtPattern::AssignPattern::Match(CurrentToken())) {
    ExprConstPtr target = stmt->stmt.Expr.value;
    RemoveToken();  // =
    ExprConstPtr value = ParseExpr();
    if (value == nullptr) {
      // The '=' is consumed: an empty right-hand side is a hard syntax
      // error (class bodies used to swallow `x = }` silently and the
      // attribute vanished from the class layout, surfacing later as a
      // far-from-source AttributeError; module level only tripped over
      // the next stray token). Newline continuation stays legal - a
      // value on the following line parses normally.
      RejectEmptyAssignRhs();
      return nullptr;
    }
    ExprPtr postTypeAnnot = ParseTypeAnnotation();  // post-value type: `a = 5 : int`
    return MakeAssignStmt(target, value, postTypeAnnot ? postTypeAnnot : firstTypeAnnotation);
  }
  SetTokenPos(reservedTokenPos);
  return nullptr;
}

// After an assignment operator is consumed, an empty right-hand side is a
// hard syntax error (see ParseAssign). Shapes with dedicated downstream
// handling keep their established diagnostics instead: the >:/<: statement
// forms (the assignment prefix is documented as dropped),
// a leading '.' (the float-literal message), and grouped/container openings
// whose backtracking produces the positioned "can not handle token" report.
// Returns normally when the shape is delegated; raises otherwise.
void Parser::RejectEmptyAssignRhs() {
  TokenConstPtr tok = CurrentToken();
  if (tok != nullptr) {
    if (tok->type == TokenType_Operator && (tok->data.op == OpId_StdCin || tok->data.op == OpId_StdCout)) {
      return;  // >:/<: statement form; ParseStdCinCout takes over downstream
    }
    if (tok->type == TokenType_Separator && (tok->data.sp == SpId_Dot || tok->data.sp == SpId_LeftParenthesis ||
                                             tok->data.sp == SpId_LeftBracket || tok->data.sp == SpId_LeftBrace)) {
      return;  // shapes with their own positioned diagnostics downstream
    }
  }
  FatalError("expected expression after '='");
}

// A subscript/slice whose '[' (and often the index expression) is already
// consumed cannot backtrack into another statement shape: silently
// unwinding made ParseStmts stop at the partial line and compile an empty
// module with exit 0. Mirror the unterminated-call twin, which is fatal.
void Parser::RejectUnterminatedSubscript() {
  std::stringstream ss;
  ss << "unterminated subscript or slice, expected ']'. unrecognized token: ";
  ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
  FatalError(ss.str());
}

// Augmented Assign, such as +=, -=, *=, /=, %=
StmtPtr Parser::ParseAugAssign() {
  size_t reservedTokenPos = TokenPos();
  // Left target.
  StmtPtr stmt = ParseStmtExpr();
  if (stmt == nullptr) {
    return nullptr;
  }
  if (StmtPattern::AugAssignPattern::Match(CurrentToken())) {
    OpId op = GetToken()->data.op;  // .=
    ExprConstPtr value = ParseExpr();
    if (value == nullptr) {
      // The augmented operator is consumed: an empty right-hand side is a
      // hard syntax error, matching the plain assignment rule.
      RejectEmptyAssignRhs();
      return nullptr;
    }
    ExprConstPtr target = stmt->stmt.Expr.value;
    return MakeAugAssignStmt(target, op, value);
  }
  SetTokenPos(reservedTokenPos);
  return nullptr;
}

StmtPtr Parser::ParseReturn() {
  if (StmtPattern::ReturnPattern::Match(CurrentToken())) {
    RemoveToken();  // return
    ExprPtr firstExpr = ParseExpr();
    // Check for comma => multi-return: `return a, b` => `return [a, b]`
    if (firstExpr != nullptr && CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
        CurrentToken()->data.sp == SpId_Comma) {
      Exprs elements;
      elements.push_back(firstExpr);
      while (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
             CurrentToken()->data.sp == SpId_Comma) {
        RemoveToken();  // ,
        ExprPtr nextExpr = ParseExpr();
        if (nextExpr == nullptr) {
          break;
        }
        elements.push_back(nextExpr);
      }
      // Build list expression [a, b, ...] and return it
      ExprPtr listExpr = NewExpr();
      listExpr->type = ExprType_List;
      listExpr->expr.List.len = elements.size();
      listExpr->expr.List.values = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * elements.size());
      for (size_t i = 0; i < elements.size(); ++i) {
        listExpr->expr.List.values[i] = elements[i];
      }
      listExpr->lineStart = elements[0]->lineStart;
      listExpr->lineEnd = elements.back()->lineEnd;
      listExpr->columnStart = elements[0]->columnStart;
      listExpr->columnEnd = elements.back()->columnEnd;
      return MakeReturnStmt(listExpr);
    }
    return MakeReturnStmt(firstExpr);
  }
  return nullptr;
}

ExprPtr Parser::ParseTypeExpr() {
  DepthGuard depthGuard{this, exprDepth_};  // self-recursive on type params
  // Check for wildcard: *
  TokenConstPtr curTok = CurrentToken();
  if (curTok != nullptr && curTok->type == TokenType_Operator && curTok->data.op == OpId_Mul) {
    int colStart = curTok->columnStart;
    int colEnd = curTok->columnEnd;
    RemoveToken();
    return MakeWildcardExpr(colStart, colEnd);
  }

  // Parse a base type name (identifier)
  ExprPtr base = ParseIdentifier();
  if (base == nullptr) {
    return nullptr;
  }
  if (base->type != ExprType_Name) {
    return base;
  }

  // Check for parameterized type: list[str], dict[str, int], list[*], list[list[str]]
  curTok = CurrentToken();
  if (curTok != nullptr && curTok->type == TokenType_Separator && curTok->data.sp == SpId_LeftBracket) {
    int bracketCol = curTok->columnStart;
    RemoveToken();  // '['

    // Parse comma-separated type parameters
    std::vector<ExprPtr> params;
    for (EVER) {
      ExprPtr param = ParseTypeExpr();
      if (param == nullptr) {
        std::stringstream ss;
        ss << "warning: invalid type parameter in type expression";
        FatalError(ss.str());
      }
      params.push_back(param);

      TokenConstPtr next = CurrentToken();
      if (next != nullptr && next->type == TokenType_Separator && next->data.sp == SpId_Comma) {
        RemoveToken();  // ','
        continue;
      }
      break;
    }

    // Expect ']'
    curTok = CurrentToken();
    if (curTok == nullptr || curTok->type != TokenType_Separator || curTok->data.sp != SpId_RightBracket) {
      std::stringstream ss;
      ss << "warning: expected ']' in type expression";
      FatalError(ss.str());
    }
    RemoveToken();  // ']'

    // Build params array
    size_t n = params.size();
    ExprConstPtr *paramsArray = nullptr;
    if (n > 0) {
      paramsArray = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * n);
      for (size_t i = 0; i < n; ++i) {
        paramsArray[i] = params[i];
      }
    }

    return MakeTypeAnnotatedExpr(base, paramsArray, n, bracketCol);
  }

  return base;
}

[[noreturn]] void Parser::RejectDanglingOperator(TokenConstPtr op) {
  // The operator token was already consumed, so the caller cannot backtrack
  // or re-parse: a missing right-hand operand is a hard syntax error instead
  // of a silently dropped statement (which used to strand the trailing
  // operator or swallow the next statement's expression as its operand).
  std::stringstream ss;
  ss << "expected expression after '" << (op != nullptr ? op->name : "operator") << "'";
  FatalError(op, ss.str());
}

void Parser::RejectCallArgAnnotation() {
  // A glued numeric suffix ("f(5:int)") produces a single literal token - no
  // separate ':' token follows, so the spaced-form check below never fires
  // and the suffix slipped through silently while "f(5 : int)" was rejected.
  // The argument's last consumed token carries the glue provenance.
  TokenConstPtr prev = PreviousToken();
  if (prev != nullptr && prev->type == TokenType_Literal && prev->gluedTypeSuffix) {
    FatalError(prev,
               "type annotation in call arguments is not supported; "
               "use type conversion instead: int(value), float(value), str(value)");
  }
  SkipCommentTokens();
  if (CurrentToken() == nullptr || CurrentToken()->type != TokenType_Separator ||
      CurrentToken()->data.sp != SpId_Colon) {
    return;
  }
  FatalError(CurrentToken(),
             "type annotation in call arguments is not supported; "
             "use type conversion instead: int(value), float(value), str(value)");
}

ExprPtr Parser::ParseTypeAnnotation() {
  if (CurrentToken() == nullptr || CurrentToken()->type != TokenType_Separator ||
      CurrentToken()->data.sp != SpId_Colon) {
    return nullptr;
  }
  RemoveToken();  // :
  ExprPtr type = ParseTypeExpr();
  if (type == nullptr) {
    std::stringstream ss;
    ss << "warning: invalid type annotation, expected type name: ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  return type;
}

StmtPtr Parser::ParseArgument() {
  ExprPtr target = ParseIdentifier();
  if (target == nullptr) {
    return nullptr;
  }
  // Parameter annotations are real syntax now: the annotation
  // travels with the parameter statement so the compiler can validate it.
  ExprPtr ann = ParseTypeAnnotation();
  if (StmtPattern::AssignPattern::Match(CurrentToken())) {
    RemoveToken();  // =
    ExprConstPtr value = ParseExpr();
    if (value == nullptr) {
      return nullptr;
    }
    ExprPtr postAnn = ParseTypeAnnotation();
    if (ann == nullptr) {
      ann = postAnn;
    }
    return MakeAssignStmt(target, value, ann);
  }
  // Bare annotated parameter (`name : type`): carry the annotation via an
  // assignment statement with a null value (the compiler reads Assign.typeName).
  if (ann != nullptr) {
    return MakeAssignStmt(target, nullptr, ann);
  }
  return MakeExprStmt(target);
}

Stmts Parser::ParseGraphArgs() {
  Stmts args;
  // (
  if (StmtPattern::GraphPattern::MatchArgsStart(CurrentToken())) {
    RemoveToken();  // (
    for (EVER) {
      StmtPtr arg = ParseArgument();
      if (arg != nullptr) {
        (void)args.emplace_back(arg);
      }
      // )
      if (StmtPattern::GraphPattern::MatchArgsEnd(CurrentToken())) {
        RemoveToken();  // )
        break;
      }
      // ,
      if (!StmtPattern::GraphPattern::MatchArgsSeparator(CurrentToken())) {
        std::stringstream ss;
        ss << "warning: invalid function arguments, expected ',' or ')': ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      RemoveToken();  // ,
    }
  }
  return args;
}

StmtPtr Parser::ParseGraphDef() {
  // function
  if (StmtPattern::GraphPattern::Match(CurrentToken())) {
    RemoveToken();  // function
    ExprConstPtr id = ParseIdentifier();
    Stmts args = ParseGraphArgs();
    // {
    if (!StmtPattern::GraphPattern::MatchBodyStart(CurrentToken()) &&
        !(lexer_->supportIndent() && StmtPattern::GraphPattern::MatchIndentBodyStart(CurrentToken()))) {
      std::stringstream ss;
      ss << "warning: invalid graph definition, expected '{': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // {, or : if support indent.
    Stmts stmts;
    (void)ParseStmts(&stmts);  // Not check result.
    // }
    if (!StmtPattern::GraphPattern::MatchBodyEnd(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid graph definition, expected '}': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    const TokenConstPtr braceEnd = CurrentToken();
    RemoveToken();  // }
    return MakeGraphStmt(id, args, stmts, braceEnd);
  }
  return nullptr;
}

Stmts Parser::ParseFunctionArgs() {
  Stmts args;
  // (
  if (StmtPattern::FunctionPattern::MatchArgsStart(CurrentToken())) {
    RemoveToken();  // (
    for (EVER) {
      StmtPtr arg = ParseArgument();
      if (arg != nullptr) {
        (void)args.emplace_back(arg);
      }
      // )
      if (StmtPattern::FunctionPattern::MatchArgsEnd(CurrentToken())) {
        RemoveToken();  // )
        break;
      }
      // ,
      if (!StmtPattern::FunctionPattern::MatchArgsSeparator(CurrentToken())) {
        std::stringstream ss;
        ss << "warning: invalid function arguments, expected ',' or ')': ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      RemoveToken();  // ,
    }
  }
  return args;
}

StmtPtr Parser::ParseFunctionDef() {
  // function
  if (StmtPattern::FunctionPattern::Match(CurrentToken())) {
    const size_t kwLineno = CurrentToken()->lineStart;
    const int kwColStart = CurrentToken()->columnStart;
    const int kwColEnd = CurrentToken()->columnEnd;
    RemoveToken();  // function
    ExprConstPtr id = ParseIdentifier();
    if (id == nullptr) {
      std::stringstream ss;
      ss << "warning: invalid function definition, function name expected: ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    return ParseFunctionTail(id, kwLineno, kwColStart, kwColEnd);
  }
  return nullptr;
}

ExprPtr Parser::ParseFunctionLiteralExpr() {
  // Anonymous function expression literal: `function(x) { ... }`.
  if (StmtPattern::FunctionPattern::Match(CurrentToken())) {
    // Do not consume statements that legitimately have a name — those are
    // handled by ParseFunctionDef. Look ahead: `function NAME(` is a def.
    const size_t kwLineno = CurrentToken()->lineStart;
    const int kwColStart = CurrentToken()->columnStart;
    const int kwColEnd = CurrentToken()->columnEnd;
    RemoveToken();  // function
    TokenConstPtr tok = CurrentToken();
    if (tok != nullptr && tok->type == TokenType_Identifier && TokenPos() + 1 < lexer_->Tokens().size() &&
        lexer_->Tokens()[TokenPos() + 1].type == TokenType_Separator &&
        lexer_->Tokens()[TokenPos() + 1].data.sp == SpId_LeftParenthesis) {
      // Named def: rewind so ParseFunctionDef sees the `function` keyword.
      size_t savedPos = TokenPos() - 1;
      SetTokenPos(savedPos);
      return nullptr;
    }
    // Position now rests on `(`; parse the tail with no identifier.
    StmtPtr funcStmt = ParseFunctionTail(nullptr, kwLineno, kwColStart, kwColEnd);
    if (funcStmt == nullptr) {
      return nullptr;
    }
    return MakeAnonFuncExpr(funcStmt);
  }
  return nullptr;
}

StmtPtr Parser::ParseFunctionTail(ExprConstPtr id, size_t kwLineno, int kwColStart, int kwColEnd) {
  // id == nullptr for anonymous functions; kw* carry the `function` keyword
  // position used as location fallback when id is absent.
  Stmts args = ParseFunctionArgs();
  // Optional return type annotation: : type
  ExprConstPtr returnType = nullptr;
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
      CurrentToken()->data.sp == SpId_Colon) {
    if (lexer_->supportIndent()) {
      // With indent support, : might be a Python-style block start (def foo():).
      // Try to parse as return type, but if next token is not { or :, restore.
      size_t savedPos = TokenPos();
      RemoveToken();  // :
      returnType = ParseTypeExpr();
      if (returnType == nullptr || (!StmtPattern::FunctionPattern::MatchBodyStart(CurrentToken()) &&
                                    !StmtPattern::FunctionPattern::MatchIndentBodyStart(CurrentToken()))) {
        SetTokenPos(savedPos);
        returnType = nullptr;
      }
    } else {
      RemoveToken();  // :
      returnType = ParseTypeExpr();
      if (returnType == nullptr) {
        std::stringstream ss;
        ss << "warning: invalid return type annotation, expected type name: ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
    }
  }
  // {
  if (!StmtPattern::FunctionPattern::MatchBodyStart(CurrentToken()) &&
      !(lexer_->supportIndent() && StmtPattern::FunctionPattern::MatchIndentBodyStart(CurrentToken()))) {
    std::stringstream ss;
    ss << "warning: invalid function definition, expected '{': ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  RemoveToken();  // {, or : if support indent.
  Stmts stmts;
  (void)ParseStmts(&stmts);  // Not check result.
  // }
  if (!StmtPattern::FunctionPattern::MatchBodyEnd(CurrentToken())) {
    std::stringstream ss;
    ss << "warning: invalid function definition, expected '}': ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  const TokenConstPtr braceEnd = CurrentToken();
  RemoveToken();  // }
  return MakeFunctionStmt(id, args, stmts, returnType, /*isAnonymous=*/id == nullptr, kwLineno, kwColStart, kwColEnd,
                          braceEnd);
}

StmtPtr Parser::ParseProperty() {
  // property NAME [= init] {
  //   get { ... }
  //   set(v) { ... }
  // }
  TokenConstPtr kwTok = CurrentToken();
  RemoveToken();  // property
  ExprConstPtr name = ParseIdentifier();
  if (name == nullptr) {
    std::stringstream ss;
    ss << "invalid property declaration, expected property name after 'property': ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  ExprConstPtr initializer = nullptr;
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Operator &&
      CurrentToken()->data.op == OpId_Assign) {
    RemoveToken();  // =
    initializer = ParseExpr();
    if (initializer == nullptr) {
      std::stringstream ss;
      ss << "invalid property declaration, expected an initializer expression after '=': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
  } else {
    // No initializer: the backing slot defaults to void (readable through
    // the getter before the first set; still constructor-bindable). The
    // synthetic `void` name matches how `x = void` parses, so the default
    // machinery treats the slot as void-valued rather than must-provide.
    initializer = MakeNameExpr("void", name->lineStart, name->lineEnd);
  }
  if (!StmtPattern::BlockPattern::MatchBodyStart(CurrentToken())) {
    std::stringstream ss;
    ss << "invalid property declaration, expected '{' with 'get'/'set' accessor blocks: ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  RemoveToken();  // {
  bool sawGet = false;
  bool sawSet = false;
  Stmts getBody;
  Stmts setBody;
  ExprConstPtr setterParam = nullptr;
  for (EVER) {
    SkipCommentTokens();
    if (StmtPattern::BlockPattern::MatchBodyEnd(CurrentToken())) {
      break;
    }
    if (CurrentToken() == nullptr || CurrentToken()->type != TokenType_Identifier) {
      std::stringstream ss;
      ss << "invalid property member, expected 'get' or 'set': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    const std::string memberName = CurrentToken()->name;
    if (memberName == "get") {
      if (sawGet) {
        FatalError(CurrentToken(), "duplicate 'get' accessor in property declaration");
      }
      RemoveToken();  // get
      if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
          CurrentToken()->data.sp == SpId_LeftParenthesis) {
        FatalError(CurrentToken(), "get takes no parameters; write 'get { ... }'");
      }
      if (!StmtPattern::BlockPattern::MatchBodyStart(CurrentToken())) {
        FatalError(CurrentToken(), "expected '{' block after 'get'");
      }
      RemoveToken();  // {
      (void)ParseStmts(&getBody);
      if (!StmtPattern::BlockPattern::MatchBodyEnd(CurrentToken())) {
        FatalError(CurrentToken(), "expected '}' to close the get accessor body");
      }
      RemoveToken();  // }
      sawGet = true;
    } else if (memberName == "set") {
      if (sawSet) {
        FatalError(CurrentToken(), "duplicate 'set' accessor in property declaration");
      }
      RemoveToken();  // set
      if (CurrentToken() == nullptr || CurrentToken()->type != TokenType_Separator ||
          CurrentToken()->data.sp != SpId_LeftParenthesis) {
        FatalError(CurrentToken(), "set requires a value parameter: write 'set(v) { ... }'");
      }
      RemoveToken();  // (
      setterParam = ParseIdentifier();
      if (setterParam == nullptr) {
        std::stringstream ss;
        ss << "invalid property setter, expected a parameter name: ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      if (CurrentToken() == nullptr || CurrentToken()->type != TokenType_Separator ||
          CurrentToken()->data.sp != SpId_RightParenthesis) {
        FatalError(CurrentToken(), "expected ')' after the setter parameter name");
      }
      RemoveToken();  // )
      if (!StmtPattern::BlockPattern::MatchBodyStart(CurrentToken())) {
        FatalError(CurrentToken(), "expected '{' block after 'set(v)'");
      }
      RemoveToken();  // {
      (void)ParseStmts(&setBody);
      if (!StmtPattern::BlockPattern::MatchBodyEnd(CurrentToken())) {
        FatalError(CurrentToken(), "expected '}' to close the set accessor body");
      }
      RemoveToken();  // }
      sawSet = true;
    } else {
      std::stringstream ss;
      ss << "invalid property member '" << memberName << "', expected 'get' or 'set'";
      FatalError(ss.str());
    }
  }
  RemoveToken();  // }
  if (!sawGet && !sawSet) {
    FatalError(kwTok, "property requires at least one accessor: declare 'get { ... }' and/or 'set(v) { ... }'");
  }
  return MakePropertyStmt(name, initializer, getBody, setterParam, setBody);
}

StmtPtr Parser::ParseClassDef() {
  // class
  if (StmtPattern::ClassPattern::Match(CurrentToken())) {
    RemoveToken();  // class
    ExprConstPtr id = ParseIdentifier();
    // The language has no anonymous class form: a missing name must be a
    // positioned error, never a null deref in MakeClassStmt.
    if (id == nullptr) {
      std::stringstream ss;
      ss << "invalid class definition, expected class name after 'class': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }

    // Parse optional inheritance list: class Child(Parent) or class Child(Parent1, Parent2)
    ExprConstPtr bases = nullptr;
    if (ExprPattern::CallPattern::MatchStart(CurrentToken())) {
      // ( base classes )
      TokenConstPtr start = GetToken();  // (
      Exprs baseClasses;
      ExprPtr baseName = ParseIdentifier();
      if (baseName != nullptr) {
        (void)baseClasses.emplace_back(baseName);
        // Parse comma-separated base classes
        for (EVER) {
          SkipCommentTokens();
          if (!ExprPattern::CallPattern::MatchSplit(CurrentToken())) {
            break;
          }
          RemoveToken();  // ,
          baseName = ParseIdentifier();
          if (baseName != nullptr) {
            (void)baseClasses.emplace_back(baseName);
          } else {
            std::stringstream ss;
            ss << "warning: invalid inheritance list, expected base class name: ";
            ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
            FatalError(ss.str());
          }
        }
      }
      if (!ExprPattern::CallPattern::MatchEnd(CurrentToken())) {
        std::stringstream ss;
        ss << "warning: invalid inheritance list, expected ')': ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      TokenConstPtr end = GetToken();  // )
      bases = MakeListExpr(start, end, baseClasses);
    }

    // {
    if (!StmtPattern::ClassPattern::MatchBodyStart(CurrentToken())) {
      std::stringstream ss;
      ss << "invalid class definition, expected '{': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // {
    ++classBodyDepth_;
    Stmts stmts;
    (void)ParseStmts(&stmts);  // Not check result.
    --classBodyDepth_;
    // }
    if (!StmtPattern::ClassPattern::MatchBodyEnd(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid class definition, expected '}': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    const TokenConstPtr braceEnd = CurrentToken();
    RemoveToken();  // }
    return MakeClassStmt(id, bases, stmts, braceEnd);
  }
  return nullptr;
}

StmtPtr Parser::ParseBlock() {
  // block
  // {
  if (!StmtPattern::BlockPattern::MatchBodyStart(CurrentToken())) {
    return nullptr;
  }
  RemoveToken();  // {
  Stmts stmts;
  (void)ParseStmts(&stmts);  // Not check result.
  // }
  if (!StmtPattern::BlockPattern::MatchBodyEnd(CurrentToken())) {
    std::stringstream ss;
    ss << "warning: invalid code block, expected '}': ";
    ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
    FatalError(ss.str());
  }
  RemoveToken();  // }
  return MakeBlockStmt(stmts);
}

StmtPtr Parser::ParseIf(bool allowElif) {
  // The else-if chain recurses here directly (no ParseStmts frame between
  // chain links), so the statement-depth guard must sit on this function
  // itself: a tens-of-thousands-link chain used to blow the native stack
  // with no diagnostic.
  DepthGuard depthGuard{this, stmtDepth_};
  // if or elif (elif only allowed in else-if chain via allowElif)
  if (StmtPattern::IfPattern::MatchIf(CurrentToken()) ||
      (allowElif && StmtPattern::IfPattern::MatchElif(CurrentToken()))) {
    RemoveToken();                         // if or elif
    ExprConstPtr condition = ParseExpr();  // condition
    if (condition == nullptr) {
      std::stringstream ss;
      ss << "invalid if statement, expected a condition "
            "expression: ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    // {
    if (!StmtPattern::IfPattern::MatchBodyStart(CurrentToken())) {
      std::stringstream ss;
      ss << "invalid if statement, expected '{': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // {
    Stmts ifBodyStmts;
    (void)ParseStmts(&ifBodyStmts);  // Not check result.
    // }
    if (!StmtPattern::IfPattern::MatchBodyEnd(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid if statement, expected '}': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // }

    // else / elif
    Stmts elseBodyStmts;
    if (StmtPattern::IfPattern::MatchElse(CurrentToken())) {
      RemoveToken();  // else

      // else if
      if (StmtPattern::IfPattern::MatchIf(CurrentToken())) {
        auto elseIfStmt = ParseIf();
        (void)elseBodyStmts.emplace_back(elseIfStmt);
        return MakeIfStmt(condition, ifBodyStmts, elseBodyStmts);
      }

      // {
      if (!StmtPattern::IfPattern::MatchBodyStart(CurrentToken())) {
        std::stringstream ss;
        ss << "warning: invalid else statement, expected '{': ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      RemoveToken();                     // {
      (void)ParseStmts(&elseBodyStmts);  // Not check result.
      // }
      if (!StmtPattern::IfPattern::MatchBodyEnd(CurrentToken())) {
        std::stringstream ss;
        ss << "warning: invalid else statement, expected '}': ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }
      RemoveToken();  // }
    } else if (StmtPattern::IfPattern::MatchElif(CurrentToken())) {
      // Don't consume 'elif' — let the recursive ParseIf(true) handle it
      auto elseIfStmt = ParseIf(true);
      (void)elseBodyStmts.emplace_back(elseIfStmt);
      return MakeIfStmt(condition, ifBodyStmts, elseBodyStmts);
    }
    return MakeIfStmt(condition, ifBodyStmts, elseBodyStmts);
  }
  return nullptr;
}

StmtPtr Parser::ParseFor() {
  // for
  if (StmtPattern::ForPattern::Match(CurrentToken())) {
    RemoveToken();                       // for
    ExprConstPtr element = ParseExpr();  // element
    if (element == nullptr) {
      std::stringstream ss;
      ss << "warning: invalid for statement, expected an element "
            "expression: ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    // :
    if (!StmtPattern::ForPattern::MatchIteratorSeparator(CurrentToken())) {
      std::stringstream ss;
      // Guiding diagnostic: Python/JS corpus writes the for-in
      // separator as 'in'; the ALang separator is ':'.
      if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Identifier && CurrentToken()->name == "in") {
        ss << "'in' is not the for-in separator; use ':' -- 'for x : arr'";
      } else {
        ss << "warning: invalid for statement, expected ':': ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      }
      FatalError(ss.str());
    }
    RemoveToken();                        // :
    ExprConstPtr iterator = ParseExpr();  // iterator
    if (iterator == nullptr) {
      std::stringstream ss;
      ss << "warning: invalid for statement, expected an iterator "
            "expression: ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    // {
    if (!StmtPattern::ForPattern::MatchBodyStart(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid for statement, expected '{': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // {
    Stmts stmts;
    (void)ParseStmts(&stmts);  // Not check result.
    // }
    if (!StmtPattern::ForPattern::MatchBodyEnd(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid for statement, expected '}': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // }
    return MakeForStmt(element, iterator, stmts);
  }
  return nullptr;
}

StmtPtr Parser::ParseWhile() {
  // while
  if (StmtPattern::WhilePattern::Match(CurrentToken())) {
    RemoveToken();                    // while
    ExprConstPtr cond = ParseExpr();  // condition
    if (cond == nullptr) {
      std::stringstream ss;
      ss << "warning: invalid while statement, expected a condition "
            "expression: ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    // {
    if (!StmtPattern::WhilePattern::MatchBodyStart(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid while statement, expected '{': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // {
    Stmts stmts;
    (void)ParseStmts(&stmts);  // Not check result.
    // }
    if (!StmtPattern::WhilePattern::MatchBodyEnd(CurrentToken())) {
      std::stringstream ss;
      ss << "warning: invalid while statement, expected '}': ";
      ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
      FatalError(ss.str());
    }
    RemoveToken();  // }
    return MakeWhileStmt(cond, stmts);
  }
  return nullptr;
}

StmtPtr Parser::ParseBreak() {
  if (StmtPattern::BreakPattern::Match(CurrentToken())) {
    RemoveToken();  // break
    return MakeBreakStmt();
  }
  return nullptr;
}

StmtPtr Parser::ParseContinue() {
  if (StmtPattern::ContinuePattern::Match(CurrentToken())) {
    RemoveToken();  // continue/cont
    return MakeContinueStmt();
  }
  return nullptr;
}

StmtPtr Parser::ParsePass() {
  if (StmtPattern::PassPattern::Match(CurrentToken())) {
    RemoveToken();  // pass
    return MakePassStmt();
  }
  return nullptr;
}

StmtPtr Parser::ParseImport() {
  if (StmtPattern::ImportPattern::Match(CurrentToken())) {
    int importColStart = CurrentToken()->columnStart;
    int importColEnd = CurrentToken()->columnEnd;
    RemoveToken();  // import

    // Parse module path: identifiers separated by / or .. for parent directory
    std::string pathStr;
    bool isFirst = true;
    int startLine = CurrentToken() ? CurrentToken()->lineStart : 0;

    for (EVER) {
      TokenConstPtr curTok = CurrentToken();

      // Check for ".." (two consecutive dots for parent directory)
      if (curTok != nullptr && curTok->type == TokenType_Separator && curTok->data.sp == SpId_Dot) {
        size_t nextPos = tokenPos_ + 1;
        TokenConstPtr nextTok = nullptr;
        if (nextPos < lexer_->Tokens().size()) {
          nextTok = &lexer_->Tokens()[nextPos];
        }
        if (nextTok != nullptr && nextTok->type == TokenType_Separator && nextTok->data.sp == SpId_Dot) {
          // Found ".." - parent directory navigation
          RemoveToken();  // first .
          RemoveToken();  // second .
          pathStr += (isFirst ? ".." : "/..");
          isFirst = false;

          // Check for / after .. (e.g., ../math)
          curTok = CurrentToken();
          if (curTok != nullptr && curTok->type == TokenType_Operator && curTok->data.op == OpId_Div) {
            RemoveToken();  // /
            // Continue to parse next segment
            continue;
          }
          // No more path after .. - check for . (symbol) or end
          break;
        }
        // Single . means symbol import starts - break out of path loop
        break;
      }

      // Parse identifier (path segment or module name)
      ExprConstPtr ident = ParseIdentifier();
      if (ident == nullptr) {
        if (!isFirst) {
          std::stringstream ss;
          ss << "invalid import statement, expected identifier after '/'";
          FatalError(ss.str());
        }
        std::stringstream ss;
        ss << "invalid import statement, expected module name: ";
        ss << (Finish() ? ToString(PreviousToken()) : ToString(CurrentToken()));
        FatalError(ss.str());
      }

      const std::string &segment = *ident->expr.Name.identifier;

      // Validate: path segment must follow identifier rules (no '.' except '..' already handled)
      // The lexer already ensures identifiers don't contain '.', so this is inherently valid

      if (!isFirst) {
        pathStr += "/";
      }
      pathStr += segment;
      isFirst = false;

      // Check for / (path separator) - treat division operator as path separator in import context
      curTok = CurrentToken();
      if (curTok != nullptr && curTok->type == TokenType_Operator && curTok->data.op == OpId_Div) {
        RemoveToken();  // /
        continue;
      }

      // No more path separators - check for . (symbol) or end
      break;
    }

    // Create moduleName expression with the full path
    int endLine = PreviousToken() ? PreviousToken()->lineEnd : startLine;
    ExprPtr moduleName = MakeNameExpr(pathStr, startLine, endLine);

    // Check for '.' (import path.symbol - symbol import from module)
    ExprConstPtr symbolName = nullptr;
    TokenConstPtr dotTok = CurrentToken();
    if (dotTok != nullptr && dotTok->type == TokenType_Separator && dotTok->data.sp == SpId_Dot) {
      RemoveToken();  // .
      symbolName = ParseIdentifier();
      if (symbolName == nullptr) {
        std::stringstream ss;
        ss << "invalid import statement, expected symbol name after '.'";
        FatalError(ss.str());
      }
    }

    // Check for 'as' keyword
    ExprConstPtr alias = nullptr;
    TokenConstPtr asTok = CurrentToken();
    if (asTok != nullptr && asTok->type == TokenType_Keyword && asTok->data.kw == KwId_as) {
      RemoveToken();  // as
      alias = ParseIdentifier();
      if (alias == nullptr) {
        std::stringstream ss;
        ss << "invalid import statement, expected alias name after 'as'";
        FatalError(ss.str());
      }
    }

    // Check for initializer list (e.g., import config(name="production", level=3))
    ExprConstPtr initializerList = nullptr;
    TokenConstPtr parenTok = CurrentToken();
    if (parenTok != nullptr && parenTok->type == TokenType_Separator && parenTok->data.sp == SpId_LeftParenthesis) {
      TokenConstPtr startTok = CurrentToken();  // Save start token (() without consuming
      RemoveToken();                            // consume (

      // Parse initializer assignments: (name="production", level=3)
      Exprs elements;
      TokenConstPtr lastTok = nullptr;
      for (EVER) {
        TokenConstPtr curTok = CurrentToken();
        if (curTok == nullptr) {
          std::stringstream ss;
          ss << "module initializer unexpected end of tokens";
          FatalError(ss.str());
        }

        // Check for closing paren
        if (curTok->type == TokenType_Separator && curTok->data.sp == SpId_RightParenthesis) {
          lastTok = CurrentToken();  // Save ) token without consuming
          RemoveToken();             // consume )
          break;
        }

        // Parse variable name (identifier)
        ExprPtr varName = ParseIdentifier();
        if (varName == nullptr) {
          std::stringstream ss;
          ss << "module initializer expects 'var = value', got: ";
          ss << ToString(curTok);
          FatalError(ss.str());
        }

        // Expect = operator
        curTok = CurrentToken();
        if (curTok == nullptr || curTok->type != TokenType_Operator || curTok->data.op != OpId_Assign) {
          std::stringstream ss;
          ss << "module initializer expects '=' after variable name, got: ";
          ss << ToString(curTok);
          FatalError(ss.str());
        }
        RemoveToken();  // consume =

        // Parse value expression
        ExprPtr value = ParseExpr();
        if (value == nullptr) {
          std::stringstream ss;
          ss << "module initializer expects value after '=', got: ";
          ss << ToString(CurrentToken());
          FatalError(ss.str());
        }

        // Create assignment expression and add to elements list
        ExprPtr assignExpr = NewExpr();
        assignExpr->type = ExprType_Call;  // Use Call to store assignment-like structure
        assignExpr->expr.Call.function = varName;
        assignExpr->expr.Call.list = value;
        assignExpr->lineStart = varName->lineStart;
        assignExpr->lineEnd = value->lineEnd;
        assignExpr->columnStart = varName->columnStart;
        assignExpr->columnEnd = value->columnEnd;
        elements.emplace_back(assignExpr);

        // Check for comma or semicolon separator (optional)
        curTok = CurrentToken();
        if (curTok != nullptr && curTok->type == TokenType_Separator && curTok->data.sp == SpId_Comma) {
          RemoveToken();  // consume ,
        } else if (curTok != nullptr && curTok->type == TokenType_Separator && curTok->data.sp == SpId_Semicolon) {
          RemoveToken();  // consume ;
        }
      }

      // Create list expression from elements
      if (!elements.empty()) {
        initializerList = MakeListExpr(startTok, lastTok ? lastTok : startTok, elements);
      }
    }

    // Detect mistaken {} initializer syntax — user wrote import config{ name=... }
    // instead of the correct import config(name=...)
    TokenConstPtr braceTok = CurrentToken();
    if (braceTok != nullptr && braceTok->type == TokenType_Separator && braceTok->data.sp == SpId_LeftBrace) {
      if (braceTok->lineStart == startLine) {
        std::stringstream ss;
        ss << "module initializer uses '()' not '{}', e.g. import config(name=\"production\")";
        FatalError(ss.str());
      }
    }

    StmtPtr importStmt = MakeImportStmt(moduleName, symbolName, alias, initializerList);
    importStmt->columnStart = importColStart;
    importStmt->columnEnd = importColEnd;
    return importStmt;
  }
  return nullptr;
}

StmtPtr Parser::ParseTry() {
  if (!StmtPattern::TryPattern::Match(CurrentToken())) {
    return nullptr;
  }
  auto tryToken = CurrentToken();
  int tryLineno = tryToken->lineStart;
  int tryColStart = tryToken->columnStart;
  int tryColEnd = tryToken->columnEnd;
  RemoveToken();  // try

  // Parse try body: { ... }
  if (!StmtPattern::GraphPattern::MatchBodyStart(CurrentToken())) {
    // The 'try' head is committed (no other statement starts with it);
    // dropping the whole try and parsing the rest as ordinary statements
    // compiled a program that does not match the source with no diagnostic.
    FatalError(tryToken, "expected '{' after try");
  }
  RemoveToken();  // {
  Stmts tryBody;
  ParseStmts(&tryBody);
  if (!StmtPattern::GraphPattern::MatchBodyEnd(CurrentToken())) {
    FatalError(tryToken, "expected '}' after try body");
  }
  RemoveToken();  // }

  // Parse catch clause(s): catch [var [: type]] { ... }
  // Grammar:
  //   catch { ... }                          -- bare catch
  //   catch var { ... }                      -- catch with variable (catches all)
  //   catch var : type { ... }               -- typed catch with variable
  std::vector<CatchClauseInfo> catches;

  while (StmtPattern::TryPattern::MatchCatch(CurrentToken())) {
    RemoveToken();  // catch
    CatchClauseInfo clause;

    // Check if bare catch (next token is '{')
    if (!StmtPattern::GraphPattern::MatchBodyStart(CurrentToken())) {
      // Not bare: parse variable name
      auto varToken = CurrentToken();
      if (varToken == nullptr || varToken->type != TokenType_Identifier) {
        // Guiding diagnostic: JS/Python corpus writes 'catch (e)'; ALang
        // catch variables carry no parentheses.
        if (varToken != nullptr && varToken->type == TokenType_Separator && varToken->data.sp == SpId_LeftParenthesis) {
          FatalError(varToken, "catch variables are written without parentheses: 'catch e {'");
        }
        FatalError(varToken != nullptr ? varToken : tryToken, "expected variable name or '{' after catch");
      }
      clause.catchVar = MakeNameExpr(varToken);
      RemoveToken();  // variable name

      // Check for optional : type annotation
      if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
          CurrentToken()->data.sp == SpId_Colon) {
        RemoveToken();  // :
        // The catch filter type-name set includes `function`;
        // it is a keyword token so ParseTypeExpr (identifier-based) rejects it.
        if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Keyword &&
            CurrentToken()->data.kw == KwId_function) {
          clause.typeName = MakeNameExpr(GetToken());
        } else {
          // Parse type expression (type name, possibly parameterized)
          clause.typeName = ParseTypeExpr();
        }
        if (clause.typeName == nullptr) {
          FatalError(tryToken, "expected type name after ':' in catch");
        }
      }
    }

    // Parse catch body: { ... }
    if (!StmtPattern::GraphPattern::MatchBodyStart(CurrentToken())) {
      if (clause.catchVar != nullptr) {
        FatalError(tryToken, "expected '{' after catch variable");
      } else {
        FatalError(tryToken, "expected '{' after catch");
      }
    }
    RemoveToken();  // {
    ParseStmts(&clause.body);
    if (!StmtPattern::GraphPattern::MatchBodyEnd(CurrentToken())) {
      FatalError(tryToken, "expected '}' after catch body");
      return nullptr;
    }
    RemoveToken();  // }

    catches.push_back(std::move(clause));
  }

  // Parse finally clause: finally { ... }
  Stmts finallyBody;
  if (StmtPattern::TryPattern::MatchFinally(CurrentToken())) {
    RemoveToken();  // finally

    if (!StmtPattern::GraphPattern::MatchBodyStart(CurrentToken())) {
      LOG_E << "expected { after finally";
      return nullptr;
    }
    RemoveToken();  // {
    ParseStmts(&finallyBody);
    if (!StmtPattern::GraphPattern::MatchBodyEnd(CurrentToken())) {
      LOG_E << "expected } after finally body";
      return nullptr;
    }
    RemoveToken();  // }
  }

  auto tryStmt = MakeTryStmt(tryBody, catches, finallyBody);
  tryStmt->lineStart = tryLineno;
  tryStmt->lineEnd = tryLineno;
  tryStmt->columnStart = tryColStart;
  tryStmt->columnEnd = tryColEnd;
  return tryStmt;
}

StmtPtr Parser::ParseThrow() {
  if (!StmtPattern::ThrowPattern::Match(CurrentToken())) {
    return nullptr;
  }
  auto throwToken = CurrentToken();
  int throwLineno = throwToken->lineStart;
  int throwColStart = throwToken->columnStart;
  int throwColEnd = throwToken->columnEnd;
  RemoveToken();  // throw

  // Optional throw value expression (throw accepts any
  // value). The value must START ON THE SAME LINE as the keyword; only `}`
  // (the bare re-throw form that closes a catch/finally body) and other
  // non-expression separators terminate the statement. Container literals are
  // separator tokens (`[` / `{`), so they must be listed as expression starts
  // explicitly; excluding them silently degraded `throw [1,2,3]` into a bare
  // re-throw and made `throw {"k": 1}` misparse as a statement block.
  SkipCommentTokens();
  ExprConstPtr value = nullptr;
  if (CurrentToken() != nullptr && CurrentToken()->type != TokenType_End &&
      CurrentToken()->lineStart == throwToken->lineStart) {
    const bool startsExpr = CurrentToken()->type != TokenType_Separator ||
                            CurrentToken()->data.sp == SpId_LeftBracket || CurrentToken()->data.sp == SpId_LeftBrace ||
                            CurrentToken()->data.sp == SpId_LeftParenthesis;
    if (startsExpr) {
      value = ParseExpr();
    }
  }
  auto stmt = MakeThrowStmt(value);
  if (value == nullptr) {
    stmt->lineStart = throwLineno;
    stmt->lineEnd = throwLineno;
    stmt->columnStart = throwColStart;
    stmt->columnEnd = throwColEnd;
  }
  return stmt;
}

StmtPtr Parser::ParseYield() {
  if (StmtPattern::YieldPattern::Match(CurrentToken())) {
    TokenConstPtr token = CurrentToken();
    RemoveToken();
    // `yield expr` marks a generator yield (the compiler tags the enclosing
    // function as a generator); bare `yield` stays the cooperative
    // coroutine yield. The value must START ON THE SAME LINE as the keyword:
    // a line break ends the statement (unlike throw, whose bare re-throw
    // form is always followed by a closing brace, `yield` regularly heads a
    // line with another statement on the next one). Same-line comment tokens
    // are skipped first so `yield  # note` stays bare.
    ExprConstPtr value = nullptr;
    SkipCommentTokens();
    if (CurrentToken() != nullptr && CurrentToken()->type != TokenType_Separator &&
        CurrentToken()->lineStart == token->lineStart) {
      value = ParseExpr();
    }
    auto stmt = MakeYieldStmt(token, value);
    if (value == nullptr) {
      stmt->lineStart = token->lineStart;
      stmt->lineEnd = token->lineEnd;
      stmt->columnStart = token->columnStart;
      stmt->columnEnd = token->columnEnd;
    }
    return stmt;
  }
  return nullptr;
}

StmtPtr Parser::ParseExtern() {
  if (!StmtPattern::ExternPattern::Match(CurrentToken())) {
    return nullptr;
  }
  auto externToken = CurrentToken();
  RemoveToken();  // extern

  std::vector<ExprConstPtr> names;
  while (true) {
    ExprPtr name = ParseIdentifier();
    if (name == nullptr) {
      std::stringstream ss;
      ss << "expected variable name after 'extern' at line " << externToken->lineStart;
      FatalError(ss.str());
    }
    names.push_back(name);

    // Check for comma separator
    if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
        CurrentToken()->data.sp == SpId_Comma) {
      RemoveToken();  // ,
    } else {
      break;
    }
  }

  return MakeExternStmt(names);
}

StmtPtr Parser::ParseStdCinCout() {
  // >: or <:
  if (StmtPattern::StdCinCoutPattern::Match(CurrentToken())) {
    const bool isStdCin = StmtPattern::StdCinCoutPattern::MatchStdCin(CurrentToken());
    RemoveToken();  // >: or <:
    ExprConstPtr value = ParseExpr();
    if (value == nullptr) {
      std::stringstream ss;
      ss << "expected expression after '" << (isStdCin ? ">:" : "<:") << "'";
      FatalError(ss.str());
    }
    if (isStdCin) {
      return MakeStdCinStmt(value);
    } else {
      return MakeStdCoutStmt(value);
    }
  }
  return nullptr;
}

StmtPtr Parser::ParserCode() {
  // Statement boundary: comments are skipped inside expressions, but a
  // Comment token at the start of a statement would otherwise be seen by
  // every statement handler that does not route through ParseExpr first.
  // Worst case: the handlers earlier in the dispatch order (extern,
  // return, bare `a : int` type-decl) fail on it, then ParseAssign's
  // expression attempt swallows the comment without rewinding on failure,
  // so those handlers never see their keyword again — `a : int` after a
  // comment line died with "can not handle token: ':'" while `a` had
  // already been consumed as an expression statement. Skip comments here
  // so every statement starts at a real token.
  // Modifier prefix (`const` / `static` / `inline`). static and inline stay
  // silent no-ops; `const` activates the read-only binding on the variable
  // declaration forms it precedes (Assign / MultiAssign / TypeDecl).
  bool sawConst = false;
  TokenConstPtr modifierTok = nullptr;
  SkipCommentTokens();
  while (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Keyword &&
         (CurrentToken()->data.kw == KwId_inline || CurrentToken()->data.kw == KwId_static ||
          CurrentToken()->data.kw == KwId_const)) {
    if (CurrentToken()->data.kw == KwId_const) {
      sawConst = true;
    } else if (modifierTok == nullptr) {
      // static/inline have no semantics anywhere in ALang (no static
      // members, no inline hinting): a silent no-op makes the modifier look
      // accepted while doing nothing. Guide instead of ignoring.
      modifierTok = CurrentToken();
    }
    RemoveToken();
    SkipCommentTokens();
  }
  if (modifierTok != nullptr) {
    FatalError(modifierTok,
               "the 'static'/'inline' modifiers have no effect in ALang and are not accepted; remove them");
  }
  // `property` accessor declaration (class-body contextual form): the token
  // lexes as an ordinary identifier, so the interception fires on the
  // `property IDENT` shape only. Outside a class body the same shape is a
  // positioned guiding error; a bare expression statement named `property`
  // (no identifier follows) still parses as itself.
  if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Identifier && CurrentToken()->name == "property") {
    TokenConstPtr next = NextToken();
    if (next != nullptr && next->type == TokenType_Identifier) {
      TokenConstPtr propTok = CurrentToken();
      if (classBodyDepth_ == 0) {
        FatalError(propTok, "the property declaration is only valid inside a class body");
      }
      if (sawConst) {
        FatalError(propTok, "the const modifier does not apply to property declarations");
      }
      return ParseProperty();
    }
  }
  // `weak` attribute modifier (class-body contextual keyword): the token
  // lexes as an ordinary identifier, so the interception only fires inside a
  // class body and only when a second identifier follows - a bare attribute
  // named `weak` still parses as itself. The statement must be a bare-name
  // attribute declaration: weak slots take no initializer (default void).
  bool sawWeak = false;
  TokenConstPtr weakTok = nullptr;
  if (classBodyDepth_ > 0 && CurrentToken() != nullptr && CurrentToken()->type == TokenType_Identifier &&
      CurrentToken()->name == "weak") {
    TokenConstPtr next = NextToken();
    if (next != nullptr && next->type == TokenType_Identifier) {
      weakTok = CurrentToken();
      RemoveToken();
      SkipCommentTokens();
      sawWeak = true;
    }
  }
  StmtPtr stmt = ParserCodeInner();
  if (sawWeak) {
    if (stmt != nullptr && stmt->type == StmtType_Expr && stmt->stmt.Expr.value != nullptr &&
        stmt->stmt.Expr.value->type == ExprType_Name) {
      ExprPtr weakExpr = NewExpr();
      weakExpr->type = ExprType_Unary;
      weakExpr->expr.Unary.op = OpId_Weak;
      weakExpr->expr.Unary.operand = stmt->stmt.Expr.value;
      weakExpr->lineStart = weakTok->lineStart;
      weakExpr->lineEnd = stmt->stmt.Expr.value->lineEnd;
      weakExpr->columnStart = weakTok->columnStart;
      weakExpr->columnEnd = stmt->stmt.Expr.value->columnEnd;
      stmt->stmt.Expr.value = weakExpr;
    } else {
      FatalError(weakTok, "the weak modifier is only valid on a bare class attribute declaration (no initializer)");
    }
  }
  if (stmt != nullptr && sawConst) {
    switch (stmt->type) {
      case StmtType_Assign: {
        stmt->stmt.Assign.isConst = true;
        break;
      }
      case StmtType_MultiAssign: {
        stmt->stmt.MultiAssign.isConst = true;
        break;
      }
      case StmtType_TypeDecl: {
        stmt->stmt.TypeDecl.isConst = true;
        break;
      }
      default: {
        break;  // const on non-declaration forms stays a silent modifier
      }
    }
  }
  return stmt;
}

StmtPtr Parser::ParserCodeInner() {
  // Extern statement (must be before other statements to declare global/outer scope variables).
  StmtPtr externStmt = ParseExtern();
  if (externStmt != nullptr || Finish()) {
    return externStmt;
  }
  // Return statement.
  StmtPtr stmt = ParseReturn();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Type declaration statement (e.g., a : int) - must be before ParseAssign.
  stmt = ParseTypeDecl();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Assign statement.
  stmt = ParseAssign();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Augmented Assign statement.
  stmt = ParseAugAssign();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Class definition.
  stmt = ParseClassDef();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Function definition.
  stmt = ParseFunctionDef();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Graph definition.
  stmt = ParseGraphDef();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // If statement.
  stmt = ParseIf();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // For statement.
  stmt = ParseFor();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // While statement.
  stmt = ParseWhile();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Break statement.
  stmt = ParseBreak();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Continue statement.
  stmt = ParseContinue();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Pass statement.
  stmt = ParsePass();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Import statement.
  stmt = ParseImport();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Try statement.
  stmt = ParseTry();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Throw statement.
  stmt = ParseThrow();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Yield statement.
  stmt = ParseYield();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Block statement.
  stmt = ParseBlock();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  // Block std cin&cout.
  stmt = ParseStdCinCout();
  if (stmt != nullptr || Finish()) {
    return stmt;
  }
  return ParseStmtExpr();
}

bool Parser::ParseStmts(StmtsPtr stmts) {
  DepthGuard depthGuard{this, stmtDepth_};  // if/while/for/class/try bodies recurse here
  while (!Finish()) {
    TokenConstPtr lastToken = CurrentToken();
    StmtPtr stmt = nullptr;
    if (errorRecovery_) {
      try {
        stmt = ParserCode();
      } catch (const frontend::FrontendFatal &) {
        // The diagnostic is already in the sink. Resync at the next
        // statement boundary; no progress possible -> rethrow (cascade
        // suppression: the same token cannot fail twice).
        const TokenConstPtr cur = CurrentToken();
        if (cur == lastRecoveryStop_) {
          throw;
        }
        if (!RecoverToStatementBoundary(lastToken)) {
          throw;
        }
        lastRecoveryStop_ = CurrentToken();
        continue;
      }
    } else {
      stmt = ParserCode();
    }
    if (stmt != nullptr) {
      LOG_D << "stmt: " << ToString(stmt);
      (void)stmts->emplace_back(std::move(stmt));
    } else if (lastToken == CurrentToken()) {  // Infinite loop, break.
      // A stuck `}` is a block close: hand it to the enclosing block
      // parser (function/class/if bodies consume it; the module level
      // handles it in ParseModule) instead of skipping it.
      const bool stuckAtBlockClose = CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
                                     CurrentToken()->data.sp == SpId_RightBrace;
      if (errorRecovery_ && !Finish() && !stuckAtBlockClose) {
        // Recovery mode: a statement that consumed nothing is skipped one
        // token at a time instead of aborting the whole parse. The skip
        // must still record the diagnostic the non-recovery pipeline
        // would raise from ParseModule (can not handle token).
        if (CurrentToken() != nullptr) {
          std::stringstream ss;
          ss << "can not handle token: " << ToString(CurrentToken());
          frontend::RecordFrontendDiag(filename(), CurrentToken()->lineStart, CurrentToken()->columnStart,
                                       CurrentToken()->columnEnd - CurrentToken()->columnStart, ss.str());
        }
        RemoveToken();
        continue;
      }
      return false;
    } else {
      if (CurrentToken() != nullptr) {
        LOG_D << "notice: handle partial tokens. last token: " << LineString(lastToken) << ": " << ToString(lastToken)
              << ", current token: " << LineString(CurrentToken()) << ": " << ToString(CurrentToken());
      }
    }
  }
  return true;
}

StmtPtr Parser::ParseModule() {
  Stmts stmts;
  while (!ParseStmts(&stmts)) {
    if (!errorRecovery_ || Finish()) {
      break;
    }
    // Recovery: record the module-level stuck token and continue with the
    // rest of the file (same diagnostic the fatal path below would raise).
    // A token the previous recovery already stopped on was diagnosed with
    // the fatal that triggered the resync - recording "can not handle
    // token" for it again would double-report one broken statement.
    std::stringstream ss;
    if (CurrentToken() != nullptr && CurrentToken()->type == TokenType_Separator &&
        CurrentToken()->data.sp == SpId_RightBrace) {
      if (CurrentToken() != lastRecoveryStop_) {
        ss << "can not handle token: " << ToString(CurrentToken());
        frontend::RecordFrontendDiag(filename(), CurrentToken()->lineStart, CurrentToken()->columnStart,
                                     CurrentToken()->columnEnd - CurrentToken()->columnStart, ss.str());
      }
      RemoveToken();
      continue;
    }
    break;
  }
  if (!ParseStmts(&stmts)) {
    TokenConstPtr tok = Finish() ? PreviousToken() : CurrentToken();
    std::stringstream ss;
    if (tok != nullptr && tok->type == TokenType_Separator && tok->data.sp == SpId_Semicolon) {
      ss << "semicolons are not used as separators for statements or expressions.";
      ss << " use whitespace and newlines instead — remove ';'";
    } else if (tok != nullptr && tok->type == TokenType_Separator && tok->data.sp == SpId_Dot) {
      // A leading '.' survives the lexer (it is the attribute separator) and
      // dies here as the first token of a statement. Give the specific
      // diagnosis instead of the generic "can not handle token".
      ss << "float literal cannot start with '.'";
    } else {
      ss << "can not handle token: " << ToString(tok);
    }
    FatalError(ss.str());
  }
  return MakeModuleStmt(stmts);
}

// Statement-boundary keywords for recovery resync.
static bool IsStatementBoundaryKeyword(KwId kw) {
  switch (kw) {
    case KwId_if:
    case KwId_elif:
    case KwId_else:
    case KwId_while:
    case KwId_for:
    case KwId_function:
    case KwId_class:
    case KwId_graph:
    case KwId_return:
    case KwId_import:
    case KwId_try:
    case KwId_catch:
    case KwId_finally:
    case KwId_throw:
    case KwId_yield:
    case KwId_break:
    case KwId_continue:
    case KwId_pass:
    case KwId_extern:
    case KwId_const:
    case KwId_co:
      return true;
    default:
      return false;
  }
}

bool Parser::RecoverToStatementBoundary(TokenConstPtr errorSite) {
  const int errorLine = errorSite != nullptr ? errorSite->lineStart : 0;
  while (!Finish()) {
    TokenConstPtr tok = CurrentToken();
    // A closing brace ends the enclosing block: stop and let the block
    // parser consume it (the broken statement's block closes normally).
    if (tok->type == TokenType_Separator && (tok->data.sp == SpId_RightBrace || tok->data.sp == SpId_Semicolon)) {
      return true;
    }
    // A statement-start keyword on any line is a fresh statement.
    if (tok->type == TokenType_Keyword && IsStatementBoundaryKeyword(tok->data.kw)) {
      return true;
    }
    // The remainder of the broken statement's line is skipped; a token on a
    // later line starts the next statement (multi-line headers lose their
    // continuation -- best effort, bounded by the sink cap).
    if (tok->lineStart > errorLine) {
      return true;
    }
    RemoveToken();
  }
  return true;
}

StmtPtr Parser::ParseCode() {
  // Diagnostics from the parse phase classify as lex/parse ([AL1xxx]).
  frontend::DiagStageGuard stageGuard{frontend::DiagStage::LexParse};
  if (module_ == nullptr) {
    module_ = ParseModule();
  }
  return module_;
}

TokenConstPtr Parser::PreviousToken() {
  if (tokenPos_ - 1 >= lexer_->Tokens().size()) {
    return nullptr;
  }
  return &lexer_->Tokens()[tokenPos_ - 1];
}

TokenConstPtr Parser::NextToken() {
  if (tokenPos_ + 1 >= lexer_->Tokens().size()) {
    return nullptr;
  }
  return &lexer_->Tokens()[tokenPos_ + 1];
}

TokenConstPtr Parser::CurrentToken() {
  if (tokenPos_ >= lexer_->Tokens().size()) {
    return nullptr;
  }
  return &lexer_->Tokens()[tokenPos_];
}

TokenConstPtr Parser::GetToken() {
  if (tokenPos_ >= lexer_->Tokens().size()) {
    if (!lexer_->Tokens().empty()) {
      FatalError(&lexer_->Tokens().back(), "warning: tokens were exhausted");
    }
    // Empty token stream: the historical path exited silently.
    throw frontend::FrontendFatal("tokens were exhausted");
  }
  const auto *token = &lexer_->Tokens()[tokenPos_];
  ++tokenPos_;
  return token;
}

void Parser::RemoveToken() {
  if (tokenPos_ >= lexer_->Tokens().size()) {
    if (!lexer_->Tokens().empty()) {
      FatalError(&lexer_->Tokens().back(), "warning: tokens were exhausted");
    }
    // Empty token stream: the historical path exited silently.
    throw frontend::FrontendFatal("tokens were exhausted");
  }
  ++tokenPos_;
}

void Parser::SkipCommentTokens() {
  while (!Finish() && ExprPattern::PrimaryPattern::MatchComment(CurrentToken())) {
    RemoveToken();
  }
}

size_t Parser::TokenPos() { return tokenPos_; }

void Parser::SetTokenPos(size_t pos) { tokenPos_ = pos; }

bool Parser::Finish() { return tokenPos_ == lexer_->Tokens().size(); }

const std::string Parser::LineString(TokenConstPtr token) {
  if (token == nullptr) {
    ReportError("null token in LineString");
  }
  int len = token->columnEnd - token->columnStart;
  if (len < 1) {
    len = 1;
  }
  return filename() + ':' + std::to_string(token->lineStart) + ':' + std::to_string(token->columnStart + 1) + ':' +
         std::to_string(len);
}

const std::string Parser::LineString() {
  TokenConstPtr token;
  if (Finish()) {
    token = PreviousToken();
  } else {
    token = CurrentToken();
  }
  return LineString(token);
}

const std::string Parser::LineString(ExprConstPtr expr) {
  int len = (expr->columnEnd > expr->columnStart) ? (expr->columnEnd - expr->columnStart) : 1;
  return filename() + ':' + std::to_string(expr->lineStart) + ':' + std::to_string(expr->columnStart + 1) + ':' +
         std::to_string(len);
}

const std::string Parser::LineString(StmtConstPtr stmt) {
  int len = (stmt->columnEnd > stmt->columnStart) ? (stmt->columnEnd - stmt->columnStart) : 1;
  return filename() + ':' + std::to_string(stmt->lineStart) + ':' + std::to_string(stmt->columnStart + 1) + ':' +
         std::to_string(len);
}

void Parser::ReportError(const std::string &msg) {
  TokenConstPtr token;
  if (Finish()) {
    token = PreviousToken();
  } else {
    token = CurrentToken();
  }
  if (token == nullptr) {
    ::ReportError(filename(), 0, 0, 0, msg);
    return;
  }
  int len = (token->columnEnd > token->columnStart) ? (token->columnEnd - token->columnStart) : 1;
  ::ReportError(filename(), token->lineStart, token->columnStart, len, msg);
}

void Parser::ReportError(TokenConstPtr token, const std::string &msg) {
  int len = (token->columnEnd > token->columnStart) ? (token->columnEnd - token->columnStart) : 1;
  ::ReportError(filename(), token->lineStart, token->columnStart, len, msg);
}

void Parser::ReportError(ExprConstPtr expr, const std::string &msg) {
  int len = (expr->columnEnd > expr->columnStart) ? (expr->columnEnd - expr->columnStart) : 1;
  ::ReportError(filename(), expr->lineStart, expr->columnStart, len, msg);
}

void Parser::ReportError(StmtConstPtr stmt, const std::string &msg) {
  int len = (stmt->columnEnd > stmt->columnStart) ? (stmt->columnEnd - stmt->columnStart) : 1;
  ::ReportError(filename(), stmt->lineStart, stmt->columnStart, len, msg);
}

void Parser::FatalError(const std::string &msg) {
  TokenConstPtr token;
  if (Finish()) {
    token = PreviousToken();
  } else {
    token = CurrentToken();
  }
  if (token == nullptr) {
    frontend::RaiseFrontendFatal(filename(), 0, 0, 0, msg);
  }
  int len = (token->columnEnd > token->columnStart) ? (token->columnEnd - token->columnStart) : 1;
  frontend::RaiseFrontendFatal(filename(), token->lineStart, token->columnStart, len, msg);
}

void Parser::FatalError(TokenConstPtr token, const std::string &msg) {
  int len = (token->columnEnd > token->columnStart) ? (token->columnEnd - token->columnStart) : 1;
  frontend::RaiseFrontendFatal(filename(), token->lineStart, token->columnStart, len, msg);
}

void Parser::FatalError(ExprConstPtr expr, const std::string &msg) {
  int len = (expr->columnEnd > expr->columnStart) ? (expr->columnEnd - expr->columnStart) : 1;
  frontend::RaiseFrontendFatal(filename(), expr->lineStart, expr->columnStart, len, msg);
}

void Parser::FatalError(StmtConstPtr stmt, const std::string &msg) {
  int len = (stmt->columnEnd > stmt->columnStart) ? (stmt->columnEnd - stmt->columnStart) : 1;
  frontend::RaiseFrontendFatal(filename(), stmt->lineStart, stmt->columnStart, len, msg);
}

constexpr int indentLen = 2;
void Parser::DumpAst() {
  class DumpNodeVisitor : public NodeVisitor {
   public:
    void Visit(StmtConstPtr stmt) override {
      ++step_;
      const size_t indent = (step_ - 1) * indentLen;
      constexpr char indent_char = ' ';
      ss_ << std::string(indent, indent_char) << "$" << (stmt != nullptr ? ToString(stmt) : "null") << '(' << ENDL;

      NodeVisitor::Visit(stmt);  // Call parent Visit here.

      ss_.seekp(-1, ss_.cur);  // Remove a '\n'
      ss_ << ')' << ENDL;
      --step_;
    }

    void Visit(ExprConstPtr expr) override {
      ++step_;
      const size_t indent = (step_ - 1) * indentLen;
      constexpr char indent_char = ' ';
      ss_ << std::string(indent, indent_char) << "!" << (expr != nullptr ? ToString(expr) : "null");
      if (expr != nullptr && expr->type != ExprType_Name && expr->type != ExprType_Literal) {
        ss_ << '(' << ENDL;
      }

      NodeVisitor::Visit(expr);  // Call parent Visit here.

      if (expr != nullptr && expr->type != ExprType_Name && expr->type != ExprType_Literal) {
        ss_.seekp(-1, ss_.cur);  // Remove a '\n'
        ss_ << ')';
      }
      ss_ << ENDL;
      --step_;
    }

    virtual void VisitList(size_t len, StmtConstPtr *stmtPtr) override {
      ++step_;
      const size_t indent = (step_ - 1) * indentLen;
      constexpr char indent_char = ' ';
      ss_ << std::string(indent, indent_char) << "Body[" << ENDL;

      NodeVisitor::VisitList(len, stmtPtr);  // Call parent Visit here.

      ss_.seekp(-1, ss_.cur);  // Remove a '\n'
      ss_ << ']' << ENDL;
      --step_;
    }

    virtual void VisitList(size_t len, ExprConstPtr *exprPtr) override {
      ss_.seekp(-1, ss_.cur);  // Remove a '\n'
      ss_ << "[" << ENDL;

      NodeVisitor::VisitList(len, exprPtr);  // Call parent Visit here.

      ss_.seekp(-1, ss_.cur);  // Remove a '\n'
      ss_ << ']' << ENDL;
    }

    const std::string dump() { return ss_.str(); }

   private:
    size_t step_{0};
    std::stringstream ss_;
  };
  auto visitor = DumpNodeVisitor();
  visitor.Visit(module_);
  std::cout << "--------------------" << std::endl;
  std::cout << "------- AST --------" << std::endl;
  std::cout << visitor.dump();
}
}  // namespace parser
}  // namespace lang
