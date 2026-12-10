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

#ifndef __PARSER_STMT_H__
#define __PARSER_STMT_H__

#include <vector>

#include "common/logger.h"
#include "lexer/token.h"
#include "parser/ast_node.h"

namespace lang {
namespace parser {
using namespace lexer;
namespace StmtPattern {
namespace ExpressionPattern {
static inline bool Match(TokenConstPtr token) { return true; }
}  // namespace ExpressionPattern

namespace AssignPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_Assign) {
    return true;
  }
  return false;
}
}  // namespace AssignPattern

namespace AugAssignPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator &&
      (token->data.op == OpId_AddAssign || token->data.op == OpId_SubAssign || token->data.op == OpId_MulAssign ||
       token->data.op == OpId_DivAssign || token->data.op == OpId_ModAssign || token->data.op == OpId_AndAssign ||
       token->data.op == OpId_OrAssign || token->data.op == OpId_XorAssign || token->data.op == OpId_ShiftLeftAssign ||
       token->data.op == OpId_ShiftRightAssign)) {
    return true;
  }
  return false;
}
}  // namespace AugAssignPattern

namespace ReturnPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_return) {
    return true;
  }
  return false;
}
}  // namespace ReturnPattern

namespace GraphPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_graph) {
    return true;
  }
  return false;
}

static inline bool MatchArgsStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftParenthesis) {
    return true;
  }
  return false;
}

static inline bool MatchArgsSeparator(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Comma) {
    return true;
  }
  return false;
}

static inline bool MatchArgsEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightParenthesis) {
    return true;
  }
  return false;
}

static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

// Support indent.
static inline bool MatchIndentBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Colon) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace GraphPattern

namespace FunctionPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_function) {
    return true;
  }
  return false;
}

static inline bool MatchArgsStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftParenthesis) {
    return true;
  }
  return false;
}

static inline bool MatchArgsSeparator(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Comma) {
    return true;
  }
  return false;
}

static inline bool MatchArgsEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightParenthesis) {
    return true;
  }
  return false;
}

static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

// Support indent.
static inline bool MatchIndentBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Colon) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace FunctionPattern

namespace ClassPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  // class and cls both map to KwId_class (cls is an alias)
  if (token->type == TokenType_Keyword && token->data.kw == KwId_class) {
    return true;
  }
  return false;
}

static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace ClassPattern

namespace BlockPattern {
static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace BlockPattern

namespace IfPattern {
static inline bool MatchIf(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_if) {
    return true;
  }
  return false;
}

static inline bool MatchElse(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_else) {
    return true;
  }
  return false;
}

static inline bool MatchElif(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_elif) {
    return true;
  }
  return false;
}

static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace IfPattern

namespace ForPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_for) {
    return true;
  }
  return false;
}

static inline bool MatchIteratorSeparator(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Colon) {
    return true;
  }
  return false;
}

static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace ForPattern

namespace WhilePattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_while) {
    return true;
  }
  return false;
}

static inline bool MatchBodyStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}

static inline bool MatchBodyEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
}  // namespace WhilePattern

namespace BreakPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_break) {
    return true;
  }
  return false;
}
}  // namespace BreakPattern

namespace ContinuePattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_continue) {
    return true;
  }
  return false;
}
}  // namespace ContinuePattern

namespace PassPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_pass) {
    return true;
  }
  return false;
}
}  // namespace PassPattern

namespace StdCinCoutPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && (token->data.op == OpId_StdCin || token->data.op == OpId_StdCout)) {
    return true;
  }
  return false;
}

static inline bool MatchStdCin(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_StdCin) {
    return true;
  }
  return false;
}

static inline bool MatchStdCout(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_StdCout) {
    return true;
  }
  return false;
}
}  // namespace StdCinCoutPattern

namespace ImportPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_import) {
    return true;
  }
  return false;
}
}  // namespace ImportPattern

namespace TryPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_try) {
    return true;
  }
  return false;
}

static inline bool MatchCatch(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_catch) {
    return true;
  }
  return false;
}
static inline bool MatchFinally(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_finally) {
    return true;
  }
  return false;
}
}  // namespace TryPattern

namespace ThrowPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_throw) {
    return true;
  }
  return false;
}
}  // namespace ThrowPattern

namespace ExternPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_extern) {
    return true;
  }
  return false;
}
}  // namespace ExternPattern

namespace YieldPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && token->data.kw == KwId_yield) {
    return true;
  }
  return false;
}
}  // namespace YieldPattern
}  // namespace StmtPattern

#ifdef DEBUG
#define RETURN_AND_TRACE_STMT_NODE(stmt)                                                                              \
  LOG_D << "TRACE STMT: " << ToString(stmt) << ", lineno: [(" << stmt->lineStart << ',' << stmt->columnStart << ")~(" \
        << stmt->lineEnd << ',' << stmt->columnEnd << "))";                                                           \
  return stmt
#else
#define RETURN_AND_TRACE_STMT_NODE(stmt) return stmt
#endif

static inline StmtPtr MakeExprStmt(ExprConstPtr expr) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Expr;
  stmt->stmt.Expr.value = expr;
  stmt->lineStart = expr->lineStart;
  stmt->lineEnd = expr->lineEnd;
  stmt->columnStart = expr->columnStart;
  stmt->columnEnd = expr->columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeTypeDeclStmt(ExprConstPtr name, ExprConstPtr typeName) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_TypeDecl;
  stmt->stmt.TypeDecl.name = name;
  stmt->stmt.TypeDecl.typeName = typeName;
  stmt->lineStart = name->lineStart;
  stmt->lineEnd = typeName->lineEnd;
  stmt->columnStart = name->columnStart;
  stmt->columnEnd = typeName->columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeAssignStmt(ExprConstPtr target, ExprConstPtr value, ExprConstPtr typeAnnotation = nullptr) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Assign;
  stmt->stmt.Assign.target = target;
  stmt->stmt.Assign.value = value;
  stmt->stmt.Assign.typeName = typeAnnotation;
  stmt->lineStart = target->lineStart;
  if (typeAnnotation != nullptr) {
    stmt->lineEnd = typeAnnotation->lineEnd;
    stmt->columnEnd = typeAnnotation->columnEnd;
  } else if (value != nullptr) {
    stmt->lineEnd = value->lineEnd;
    stmt->columnEnd = value->columnEnd;
  } else {
    stmt->lineEnd = target->lineEnd;
    stmt->columnEnd = target->columnEnd;
  }
  stmt->columnStart = target->columnStart;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeMultiAssignStmt(ExprConstPtr *targets, ExprConstPtr *typeAnnotations, size_t targetsLen,
                                          ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_MultiAssign;
  stmt->stmt.MultiAssign.targetsLen = targetsLen;
  if (targetsLen > 0) {
    stmt->stmt.MultiAssign.targets = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * targetsLen);
    for (size_t i = 0; i < targetsLen; ++i) {
      stmt->stmt.MultiAssign.targets[i] = targets[i];
    }
    stmt->stmt.MultiAssign.typeAnnotations = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * targetsLen);
    for (size_t i = 0; i < targetsLen; ++i) {
      stmt->stmt.MultiAssign.typeAnnotations[i] = typeAnnotations[i];
    }
    stmt->stmt.MultiAssign.value = value;
    stmt->lineStart = targets[0]->lineStart;
    stmt->lineEnd = value->lineEnd;
    stmt->columnStart = targets[0]->columnStart;
    stmt->columnEnd = value->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeAugAssignStmt(ExprConstPtr target, OpId op, ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_AugAssign;
  stmt->stmt.AugAssign.target = target;
  switch (op) {
    case OpId_AddAssign: {
      stmt->stmt.AugAssign.op = OpId_Add;
      break;
    }
    case OpId_SubAssign: {
      stmt->stmt.AugAssign.op = OpId_Sub;
      break;
    }
    case OpId_MulAssign: {
      stmt->stmt.AugAssign.op = OpId_Mul;
      break;
    }
    case OpId_DivAssign: {
      stmt->stmt.AugAssign.op = OpId_Div;
      break;
    }
    case OpId_ModAssign: {
      stmt->stmt.AugAssign.op = OpId_Mod;
      break;
    }
    case OpId_AndAssign: {
      stmt->stmt.AugAssign.op = OpId_BitwiseAnd;
      break;
    }
    case OpId_OrAssign: {
      stmt->stmt.AugAssign.op = OpId_BitwiseOr;
      break;
    }
    case OpId_XorAssign: {
      stmt->stmt.AugAssign.op = OpId_BitwiseXor;
      break;
    }
    case OpId_ShiftLeftAssign: {
      stmt->stmt.AugAssign.op = OpId_ShiftLeft;
      break;
    }
    case OpId_ShiftRightAssign: {
      stmt->stmt.AugAssign.op = OpId_ShiftRight;
      break;
    }
    default: {
      return nullptr;
    }
  }
  stmt->stmt.AugAssign.value = value;
  stmt->lineStart = target->lineStart;
  stmt->lineEnd = value->lineEnd;
  stmt->columnStart = target->columnStart;
  stmt->columnEnd = value->columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeReturnStmt(ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Return;
  stmt->stmt.Return.value = value;
  if (value != nullptr) {
    stmt->lineStart = value->lineStart;
    stmt->lineEnd = value->lineEnd;
    stmt->columnStart = value->columnStart;
    stmt->columnEnd = value->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeGraphStmt(ExprConstPtr id, const Stmts &args, const Stmts &body,
                                    TokenConstPtr closeTok = nullptr) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Graph;
  stmt->stmt.Graph.name = id;
  stmt->stmt.Graph.argsLen = args.size();
  stmt->stmt.Graph.args = args.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * args.size()) : nullptr;
  for (size_t i = 0; i < args.size(); ++i) {
    stmt->stmt.Graph.args[i] = args[i];
  }
  stmt->stmt.Graph.len = body.size();
  stmt->stmt.Graph.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.Graph.body[i] = body[i];
  }
  stmt->lineStart = id->lineStart;
  stmt->columnStart = id->columnStart;
  // Row range: the statement owns its whole block, so the closing brace's
  // row is the true end (a dropped-on-recovery body must not collapse the
  // span above lines the block still covers); without a closing token the
  // last body statement's end stays the fallback.
  if (closeTok != nullptr) {
    stmt->lineEnd = closeTok->lineEnd;
    stmt->columnEnd = closeTok->columnEnd;
  } else {
    if (!body.empty()) {
      stmt->lineEnd = body.back()->lineEnd;
    }
    if (!body.empty()) {
      stmt->columnEnd = body.back()->columnEnd;
    }
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeFunctionStmt(ExprConstPtr id, const Stmts &args, const Stmts &body,
                                       ExprConstPtr returnType = nullptr, bool isAnonymous = false, size_t kwLineno = 0,
                                       int kwColStart = 0, int kwColEnd = 0, TokenConstPtr closeTok = nullptr) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Function;
  stmt->stmt.Function.name = id;
  stmt->stmt.Function.isAnonymous = isAnonymous;
  stmt->stmt.Function.argsLen = args.size();
  stmt->stmt.Function.args = args.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * args.size()) : nullptr;
  for (size_t i = 0; i < args.size(); ++i) {
    stmt->stmt.Function.args[i] = args[i];
  }
  stmt->stmt.Function.len = body.size();
  stmt->stmt.Function.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.Function.body[i] = body[i];
  }
  stmt->stmt.Function.returnType = returnType;
  // Location: prefer the name expr; for anonymous literals fall back to the
  // `function` keyword position so compiler diagnostics keep line/column.
  stmt->lineStart = id != nullptr ? id->lineStart : kwLineno;
  stmt->columnStart = id != nullptr ? id->columnStart : kwColStart;
  // Row range: the statement owns its whole block, so the closing brace's
  // row is the true end (a dropped-on-recovery body must not collapse the
  // span above lines the block still covers); without a closing token the
  // body's end stays the fallback.
  if (closeTok != nullptr) {
    stmt->lineEnd = closeTok->lineEnd;
    stmt->columnEnd = closeTok->columnEnd;
  } else {
    if (!body.empty()) {
      stmt->lineEnd = body.back()->lineEnd;
    } else {
      stmt->lineEnd = id != nullptr ? id->lineEnd : kwLineno;
    }
    if (!body.empty()) {
      stmt->columnEnd = body.back()->columnEnd;
    } else {
      stmt->columnEnd = id != nullptr ? id->columnEnd : kwColEnd;
    }
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeClassStmt(ExprConstPtr id, ExprConstPtr bases, const Stmts &body,
                                    TokenConstPtr closeTok = nullptr) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Class;
  stmt->stmt.Class.name = id;
  stmt->stmt.Class.bases = bases;
  stmt->stmt.Class.len = body.size();
  stmt->stmt.Class.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.Class.body[i] = body[i];
  }
  stmt->lineStart = id->lineStart;
  stmt->columnStart = id->columnStart;
  // Row range: the statement owns its whole block, so the closing brace's
  // row is the true end (a dropped-on-recovery body must not collapse the
  // span above lines the block still covers); without a closing token the
  // body's end stays the fallback.
  if (closeTok != nullptr) {
    stmt->lineEnd = closeTok->lineEnd;
    stmt->columnEnd = closeTok->columnEnd;
  } else {
    int lineEnd;
    if (body.empty()) {
      lineEnd = id->lineEnd;
    } else {
      lineEnd = body.back()->lineEnd;
    }
    stmt->lineEnd = lineEnd;
    int columnEnd;
    if (body.empty()) {
      columnEnd = id->columnEnd;
    } else {
      columnEnd = body.back()->columnEnd;
    }
    stmt->columnEnd = columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakePropertyStmt(ExprConstPtr name, ExprConstPtr initializer, const Stmts &getBody,
                                       ExprConstPtr setterParam, const Stmts &setBody) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Property;
  stmt->stmt.Property.name = name;
  stmt->stmt.Property.initializer = initializer;
  stmt->stmt.Property.getLen = getBody.size();
  stmt->stmt.Property.getBody =
    getBody.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * getBody.size()) : nullptr;
  for (size_t i = 0; i < getBody.size(); ++i) {
    stmt->stmt.Property.getBody[i] = getBody[i];
  }
  stmt->stmt.Property.setLen = setBody.size();
  stmt->stmt.Property.setBody =
    setBody.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * setBody.size()) : nullptr;
  for (size_t i = 0; i < setBody.size(); ++i) {
    stmt->stmt.Property.setBody[i] = setBody[i];
  }
  stmt->stmt.Property.setterParam = setterParam;
  stmt->lineStart = name->lineStart;
  stmt->columnStart = name->columnStart;
  int lineEnd = name->lineEnd;
  int columnEnd = name->columnEnd;
  for (const auto &part : {&getBody, &setBody}) {
    if (!part->empty()) {
      if (part->back()->lineEnd > lineEnd) {
        lineEnd = part->back()->lineEnd;
        columnEnd = part->back()->columnEnd;
      }
    }
  }
  stmt->lineEnd = lineEnd;
  stmt->columnEnd = columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeBlockStmt(const Stmts &body) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Block;
  stmt->stmt.Block.len = body.size();
  stmt->stmt.Block.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.Block.body[i] = body[i];
  }

  if (!body.empty()) {
    stmt->lineStart = body.front()->lineStart;
    stmt->lineEnd = body.back()->lineEnd;
    stmt->columnStart = body.front()->columnStart;
    stmt->columnEnd = body.back()->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeStdCinStmt(ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_StdCin;
  stmt->stmt.StdCin.value = value;
  if (value != nullptr) {
    stmt->lineStart = value->lineStart;
    stmt->lineEnd = value->lineEnd;
    stmt->columnStart = value->columnStart;
    stmt->columnEnd = value->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeStdCoutStmt(ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_StdCout;
  stmt->stmt.StdCin.value = value;
  if (value != nullptr) {
    stmt->lineStart = value->lineStart;
    stmt->lineEnd = value->lineEnd;
    stmt->columnStart = value->columnStart;
    stmt->columnEnd = value->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeIfStmt(ExprConstPtr cond, const Stmts &ifBody, const Stmts &elseBody) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_If;
  stmt->stmt.If.condition = cond;
  stmt->stmt.If.ifLen = ifBody.size();
  stmt->stmt.If.ifBody = ifBody.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * ifBody.size()) : nullptr;
  for (size_t i = 0; i < ifBody.size(); ++i) {
    stmt->stmt.If.ifBody[i] = ifBody[i];
  }
  stmt->stmt.If.elseLen = elseBody.size();
  stmt->stmt.If.elseBody =
    elseBody.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * elseBody.size()) : nullptr;
  for (size_t i = 0; i < elseBody.size(); ++i) {
    stmt->stmt.If.elseBody[i] = elseBody[i];
  }
  stmt->lineStart = cond->lineStart;
  int lineEnd;
  if (!elseBody.empty()) {
    lineEnd = elseBody.back()->lineEnd;
  } else if (!ifBody.empty()) {
    lineEnd = ifBody.back()->lineEnd;
  } else {
    lineEnd = cond->lineEnd;
  }
  stmt->lineEnd = lineEnd;
  stmt->columnStart = cond->columnStart;
  int columnEnd;
  if (!elseBody.empty()) {
    columnEnd = elseBody.back()->columnEnd;
  } else if (!ifBody.empty()) {
    columnEnd = ifBody.back()->columnEnd;
  } else {
    columnEnd = cond->columnEnd;
  }
  stmt->columnEnd = columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeForStmt(ExprConstPtr elem, ExprConstPtr iter, const Stmts &body) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_For;
  stmt->stmt.For.element = elem;
  stmt->stmt.For.iterator = iter;
  stmt->stmt.For.len = body.size();
  stmt->stmt.For.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.For.body[i] = body[i];
  }
  stmt->lineStart = elem->lineStart;
  int lineEnd;
  if (!body.empty()) {
    lineEnd = body.back()->lineEnd;
  } else {
    lineEnd = iter->lineEnd;
  }
  stmt->lineEnd = lineEnd;
  stmt->columnStart = elem->columnStart;
  int columnEnd;
  if (!body.empty()) {
    columnEnd = body.back()->columnEnd;
  } else {
    columnEnd = iter->columnEnd;
  }
  stmt->columnEnd = columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeWhileStmt(ExprConstPtr cond, const Stmts &body) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_While;
  stmt->stmt.While.condition = cond;
  stmt->stmt.While.len = body.size();
  stmt->stmt.While.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.While.body[i] = body[i];
  }
  stmt->lineStart = cond->lineStart;
  int lineEnd;
  if (!body.empty()) {
    lineEnd = body.back()->lineEnd;
  } else {
    lineEnd = cond->lineEnd;
  }
  stmt->lineEnd = lineEnd;
  stmt->columnStart = cond->columnStart;
  int columnEnd;
  if (!body.empty()) {
    columnEnd = body.back()->columnEnd;
  } else {
    columnEnd = cond->columnEnd;
  }
  stmt->columnEnd = columnEnd;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeBreakStmt() {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Break;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeContinueStmt() {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Continue;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakePassStmt() {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Pass;
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeExternStmt(const std::vector<ExprConstPtr> &names) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Extern;
  stmt->stmt.Extern.len = names.size();
  stmt->stmt.Extern.names = names.size() > 0 ? (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * names.size()) : nullptr;
  for (size_t i = 0; i < names.size(); ++i) {
    stmt->stmt.Extern.names[i] = names[i];
  }
  if (!names.empty()) {
    stmt->lineStart = names.front()->lineStart;
    stmt->lineEnd = names.back()->lineEnd;
    stmt->columnStart = names.front()->columnStart;
    stmt->columnEnd = names.back()->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeModuleStmt(const Stmts &body) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Module;
  stmt->stmt.Module.len = body.size();
  stmt->stmt.Module.body = body.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * body.size()) : nullptr;
  for (size_t i = 0; i < body.size(); ++i) {
    stmt->stmt.Module.body[i] = body[i];
  }
  if (!body.empty()) {
    stmt->lineStart = body.front()->lineStart;
    stmt->lineEnd = body.back()->lineEnd;
    stmt->columnStart = body.front()->columnStart;
    stmt->columnEnd = body.back()->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeImportStmt(ExprConstPtr moduleName, ExprConstPtr symbolName = nullptr,
                                     ExprConstPtr alias = nullptr, ExprConstPtr initializerList = nullptr) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Import;
  stmt->stmt.Import.moduleName = moduleName;
  stmt->stmt.Import.symbolName = symbolName;
  stmt->stmt.Import.alias = alias;
  stmt->stmt.Import.initializerList = initializerList;
  if (moduleName != nullptr) {
    stmt->lineStart = moduleName->lineStart;
    stmt->lineEnd = moduleName->lineEnd;
    stmt->columnStart = moduleName->columnStart;
    stmt->columnEnd = moduleName->columnEnd;
  }
  if (initializerList != nullptr) {
    stmt->lineEnd = initializerList->lineEnd;
    stmt->columnEnd = initializerList->columnEnd;
  } else if (alias != nullptr) {
    stmt->lineEnd = alias->lineEnd;
    stmt->columnEnd = alias->columnEnd;
  } else if (symbolName != nullptr) {
    stmt->lineEnd = symbolName->lineEnd;
    stmt->columnEnd = symbolName->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}
struct CatchClauseInfo {
  ExprConstPtr typeName{nullptr};  // type filter (nullptr = catch all)
  ExprConstPtr catchVar{nullptr};  // catch variable (nullptr = bare)
  Stmts body;
};

static inline StmtPtr MakeTryStmt(const Stmts &tryBody, const std::vector<CatchClauseInfo> &catches,
                                  const Stmts &finallyBody = {}) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Try;
  // NewStmt() mallocs without construction, so the Stmt NSDMI initializers
  // (-1) never run. Set them explicitly: ParseTry overrides these with the
  // real `try` token position; without this, CompileTry emits instructions
  // with garbage columns and a typed-catch re-throw reports a bogus span.
  stmt->lineStart = -1;
  stmt->lineEnd = -1;
  stmt->columnStart = -1;
  stmt->columnEnd = -1;
  stmt->stmt.Try.tryLen = tryBody.size();
  stmt->stmt.Try.tryBody = tryBody.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * tryBody.size()) : nullptr;
  memcpy(stmt->stmt.Try.tryBody, tryBody.data(), sizeof(StmtConstPtr) * tryBody.size());
  stmt->stmt.Try.catchCount = catches.size();
  if (catches.size() > 0) {
    stmt->stmt.Try.catchTypeNames = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * catches.size());
    stmt->stmt.Try.catchVars = (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * catches.size());
    stmt->stmt.Try.catchBodyLens = (size_t *)malloc(sizeof(size_t) * catches.size());
    stmt->stmt.Try.catchBodies = (StmtConstPtr **)malloc(sizeof(StmtConstPtr *) * catches.size());
    for (size_t i = 0; i < catches.size(); ++i) {
      stmt->stmt.Try.catchTypeNames[i] = catches[i].typeName;
      stmt->stmt.Try.catchVars[i] = catches[i].catchVar;
      stmt->stmt.Try.catchBodyLens[i] = catches[i].body.size();
      stmt->stmt.Try.catchBodies[i] = (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * catches[i].body.size());
      memcpy(stmt->stmt.Try.catchBodies[i], catches[i].body.data(), sizeof(StmtConstPtr) * catches[i].body.size());
    }
  } else {
    stmt->stmt.Try.catchTypeNames = nullptr;
    stmt->stmt.Try.catchVars = nullptr;
    stmt->stmt.Try.catchBodyLens = nullptr;
    stmt->stmt.Try.catchBodies = nullptr;
  }
  stmt->stmt.Try.finallyLen = finallyBody.size();
  stmt->stmt.Try.finallyBody =
    finallyBody.size() > 0 ? (StmtConstPtr *)malloc(sizeof(StmtConstPtr) * finallyBody.size()) : nullptr;
  memcpy(stmt->stmt.Try.finallyBody, finallyBody.data(), sizeof(StmtConstPtr) * finallyBody.size());
  if (tryBody.size() > 0) {
    stmt->lineStart = tryBody[0]->lineStart;
  }
  if (finallyBody.size() > 0) {
    stmt->lineEnd = finallyBody[finallyBody.size() - 1]->lineEnd;
    stmt->columnEnd = finallyBody[finallyBody.size() - 1]->columnEnd;
  } else if (catches.size() > 0 && catches.back().body.size() > 0) {
    stmt->lineEnd = catches.back().body.back()->lineEnd;
    stmt->columnEnd = catches.back().body.back()->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeThrowStmt(ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Throw;
  stmt->stmt.Throw.value = value;
  if (value != nullptr) {
    stmt->lineStart = value->lineStart;
    stmt->lineEnd = value->lineEnd;
    stmt->columnStart = value->columnStart;
    stmt->columnEnd = value->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

static inline StmtPtr MakeYieldStmt(TokenConstPtr token, ExprConstPtr value) {
  StmtPtr stmt = NewStmt();
  stmt->type = StmtType_Yield;
  stmt->stmt.Yield.value = value;
  if (value != nullptr) {
    stmt->lineStart = value->lineStart;
    stmt->lineEnd = value->lineEnd;
    stmt->columnStart = value->columnStart;
    stmt->columnEnd = value->columnEnd;
  } else {
    stmt->lineStart = token->lineStart;
    stmt->lineEnd = token->lineEnd;
    stmt->columnStart = token->columnStart;
    stmt->columnEnd = token->columnEnd;
  }
  RETURN_AND_TRACE_STMT_NODE(stmt);
}

}  // namespace parser
}  // namespace lang

#endif  // __PARSER_STMT_H__