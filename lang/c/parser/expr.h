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

#ifndef __PARSER_EXPR_H__
#define __PARSER_EXPR_H__

#include <vector>

#include "common/logger.h"
#include "lexer/token.h"
#include "parser/ast_node.h"

namespace lang {
namespace parser {
using namespace lexer;
namespace ExprPattern {
namespace LogicalPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && (token->data.op == OpId_LogicalOr || token->data.op == OpId_LogicalAnd)) {
    return true;
  }
  return false;
}

static inline bool MatchOr(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_LogicalOr) {
    return true;
  }
  return false;
}

static inline bool MatchAnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_LogicalAnd) {
    return true;
  }
  return false;
}
}  // namespace LogicalPattern

namespace BitwiseOrPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_BitwiseOr) {
    return true;
  }
  return false;
}
}  // namespace BitwiseOrPattern

namespace BitwiseXorPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_BitwiseXor) {
    return true;
  }
  return false;
}
}  // namespace BitwiseXorPattern

namespace BitwiseAndPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_BitwiseAnd) {
    return true;
  }
  return false;
}
}  // namespace BitwiseAndPattern

namespace ShiftPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && (token->data.op == OpId_ShiftLeft || token->data.op == OpId_ShiftRight)) {
    return true;
  }
  return false;
}
}  // namespace ShiftPattern

namespace ComparisonPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator &&
      (token->data.op == OpId_Equal || token->data.op == OpId_GreaterEqual || token->data.op == OpId_LessEqual ||
       token->data.op == OpId_GreaterThan || token->data.op == OpId_LessThan || token->data.op == OpId_NotEqual)) {
    return true;
  }
  return false;
}
}  // namespace ComparisonPattern

namespace AdditivePattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && (token->data.op == OpId_Add || token->data.op == OpId_Sub)) {
    return true;
  }
  return false;
}
}  // namespace AdditivePattern

namespace MultiplicativePattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator &&
      (token->data.op == OpId_Mul || token->data.op == OpId_Div || token->data.op == OpId_Mod)) {
    return true;
  }
  return false;
}
}  // namespace MultiplicativePattern

namespace UnaryPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Operator && token->data.op == OpId_Sub) {
    return true;
  }
  return false;
}
}  // namespace UnaryPattern

namespace TernaryPattern {
static inline bool MatchQuestion(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Question) {
    return true;
  }
  return false;
}

static inline bool MatchColon(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Colon) {
    return true;
  }
  return false;
}
}  // namespace TernaryPattern

namespace CallPattern {
static inline bool MatchStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftParenthesis) {
    return true;
  }
  return false;
}

static inline bool MatchSplit(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Comma) {
    return true;
  }
  return false;
}

static inline bool MatchEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightParenthesis) {
    return true;
  }
  return false;
}

static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (MatchStart(token) || MatchSplit(token) || MatchEnd(token)) {
    return true;
  }
  return false;
}
}  // namespace CallPattern

namespace AttributePattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Dot) {
    return true;
  }
  return false;
}
}  // namespace AttributePattern

namespace SubscriptPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBracket) {
    return true;
  }
  return false;
}
}  // namespace SubscriptPattern

namespace ListPattern {
static inline bool MatchStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBracket) {
    return true;
  }
  return false;
}

static inline bool MatchSplit(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Comma) {
    return true;
  }
  return false;
}

static inline bool MatchEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBracket) {
    return true;
  }
  return false;
}

static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (MatchStart(token) || MatchSplit(token) || MatchEnd(token)) {
    return true;
  }
  return false;
}
}  // namespace ListPattern

namespace DictPattern {
static inline bool MatchStart(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_LeftBrace) {
    return true;
  }
  return false;
}
static inline bool MatchSplit(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_Comma) {
    return true;
  }
  return false;
}
static inline bool MatchEnd(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Separator && token->data.sp == SpId_RightBrace) {
    return true;
  }
  return false;
}
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (MatchStart(token) || MatchSplit(token) || MatchEnd(token)) {
    return true;
  }
  return false;
}
}  // namespace DictPattern

namespace PrimaryPattern {
static inline bool Match(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword || token->type == TokenType_Identifier || token->type == TokenType_Literal) {
    return true;
  }
  return false;
}

static inline bool MatchKeyword(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword) {
    return true;
  }
  return false;
}

static inline bool MatchKeywordOps(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && (token->data.kw == KwId_ops)) {
    return true;
  }
  return false;
}

static inline bool MatchKeywordThis(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && (token->data.kw == KwId_this)) {
    return true;
  }
  return false;
}

static inline bool MatchKeywordVoid(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && (token->data.kw == KwId_void)) {
    return true;
  }
  return false;
}

static inline bool MatchIdentifier(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Identifier) {
    return true;
  }
  return false;
}

static inline bool MatchKeywordCo(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Keyword && (token->data.kw == KwId_co)) {
    return true;
  }
  return false;
}

static inline bool MatchLiteral(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Literal) {
    return true;
  }
  return false;
}

static inline bool MatchComment(TokenConstPtr token) {
  if (token == nullptr) {
    return false;
  }
  if (token->type == TokenType_Comment) {
    return true;
  }
  return false;
}
}  // namespace PrimaryPattern
}  // namespace ExprPattern

#ifdef DEBUG
#define RETURN_AND_TRACE_EXPR_NODE(expr)                                                                              \
  LOG_D << "TRACE EXPR: " << ToString(expr) << ", lineno: [(" << expr->lineStart << ',' << expr->columnStart << ")~(" \
        << expr->lineEnd << ',' << expr->columnEnd << "))";                                                           \
  return expr
#else
#define RETURN_AND_TRACE_EXPR_NODE(expr) return expr
#endif

static inline ExprPtr MakeBinaryExpr(TokenConstPtr op, ExprConstPtr left, ExprConstPtr right) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Binary;
  expr->expr.Binary.op = op->data.op;
  expr->expr.Binary.left = left;
  expr->expr.Binary.right = right;
  expr->lineStart = left->lineStart;
  expr->lineEnd = right->lineEnd;
  expr->columnStart = left->columnStart;
  expr->columnEnd = right->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeTernaryExpr(ExprConstPtr condition, ExprConstPtr trueExpr, ExprConstPtr falseExpr) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Ternary;
  expr->expr.Ternary.condition = condition;
  expr->expr.Ternary.trueExpr = trueExpr;
  expr->expr.Ternary.falseExpr = falseExpr;
  expr->lineStart = condition->lineStart;
  expr->lineEnd = falseExpr->lineEnd;
  expr->columnStart = condition->columnStart;
  expr->columnEnd = falseExpr->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeUnaryExpr(TokenConstPtr op, ExprConstPtr operand) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Unary;
  expr->expr.Unary.op = op->data.op;
  expr->expr.Unary.operand = operand;
  expr->lineStart = op->lineStart;
  expr->lineEnd = operand->lineEnd;
  expr->columnStart = op->columnStart;
  expr->columnEnd = operand->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeNameExpr(TokenConstPtr name) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Name;
  expr->expr.Name.identifier = new std::string(name->name);
  expr->lineStart = name->lineStart;
  expr->lineEnd = name->lineEnd;
  expr->columnStart = name->columnStart;
  expr->columnEnd = name->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeNameExpr(const std::string &name, int lineStart, int lineEnd) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Name;
  expr->expr.Name.identifier = new std::string(name);
  expr->lineStart = lineStart;
  expr->lineEnd = lineEnd;
  expr->columnStart = 0;
  expr->columnEnd = 0;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeLiteralExpr(TokenConstPtr literal) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Literal;
  expr->expr.Literal.kind = literal->data.lt;
  expr->expr.Literal.value = &literal->name;
  expr->lineStart = literal->lineStart;
  expr->lineEnd = literal->lineEnd;
  expr->columnStart = literal->columnStart;
  expr->columnEnd = literal->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeListExpr(TokenConstPtr start, TokenConstPtr end, Exprs &elements) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_List;
  expr->expr.List.len = elements.size();
  expr->expr.List.values =
    elements.size() > 0 ? (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * elements.size()) : nullptr;
  for (size_t i = 0; i < elements.size(); ++i) {
    expr->expr.List.values[i] = elements[i];
  }
  expr->lineStart = start->lineStart;
  expr->lineEnd = end->lineEnd;
  expr->columnStart = start->columnStart;
  expr->columnEnd = end->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeDictExpr(TokenConstPtr start, TokenConstPtr end, Exprs &keys, Exprs &values) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Dict;
  expr->expr.Dict.len = keys.size();
  expr->expr.Dict.keys = keys.size() > 0 ? (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * keys.size()) : nullptr;
  expr->expr.Dict.values = values.size() > 0 ? (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * values.size()) : nullptr;
  for (size_t i = 0; i < keys.size(); ++i) {
    expr->expr.Dict.keys[i] = keys[i];
    expr->expr.Dict.values[i] = values[i];
  }
  expr->lineStart = start->lineStart;
  expr->lineEnd = end->lineEnd;
  expr->columnStart = start->columnStart;
  expr->columnEnd = end->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeSetExpr(TokenConstPtr start, TokenConstPtr end, Exprs &elements) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Set;
  expr->expr.Set.len = elements.size();
  expr->expr.Set.values =
    elements.size() > 0 ? (ExprConstPtr *)malloc(sizeof(ExprConstPtr) * elements.size()) : nullptr;
  for (size_t i = 0; i < elements.size(); ++i) {
    expr->expr.Set.values[i] = elements[i];
  }
  expr->lineStart = start->lineStart;
  expr->lineEnd = end->lineEnd;
  expr->columnStart = start->columnStart;
  expr->columnEnd = end->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeCallExpr(ExprConstPtr func, ExprConstPtr group) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Call;
  expr->expr.Call.function = func;
  expr->expr.Call.list = group;
  expr->lineStart = func->lineStart;
  expr->lineEnd = group->lineEnd;
  expr->columnStart = func->columnStart;
  expr->columnEnd = group->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeKwPairExpr(ExprConstPtr name, ExprConstPtr value) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_KwPair;
  expr->expr.KwPair.name = name;
  expr->expr.KwPair.value = value;
  expr->lineStart = name->lineStart;
  expr->lineEnd = value->lineEnd;
  expr->columnStart = name->columnStart;
  expr->columnEnd = value->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeAttributeExpr(ExprConstPtr entity, ExprConstPtr attribute) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Attribute;
  expr->expr.Attribute.entity = entity;
  expr->expr.Attribute.attribute = attribute;
  expr->lineStart = entity->lineStart;
  expr->lineEnd = attribute->lineEnd;
  expr->columnStart = entity->columnStart;
  expr->columnEnd = attribute->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeSubscriptExpr(ExprConstPtr entity, ExprConstPtr index, int bracketCol = 0) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Subscript;
  expr->expr.Subscript.entity = entity;
  expr->expr.Subscript.index = index;
  expr->lineStart = entity->lineStart;
  expr->lineEnd = index->lineEnd;
  expr->columnStart = bracketCol > 0 ? bracketCol : entity->columnStart;
  expr->columnEnd = index->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeSliceExpr(ExprConstPtr entity, ExprConstPtr start, ExprConstPtr end, ExprConstPtr step,
                                    int bracketCol = 0) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Slice;
  expr->expr.Slice.entity = entity;
  expr->expr.Slice.start = start;
  expr->expr.Slice.end = end;
  expr->expr.Slice.step = step;
  expr->lineStart = entity->lineStart;
  ExprConstPtr lastNonNull = step ? step : (end ? end : (start ? start : entity));
  expr->lineEnd = lastNonNull->lineEnd;
  expr->columnStart = bracketCol > 0 ? bracketCol : entity->columnStart;
  expr->columnEnd = lastNonNull->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeTypeAnnotatedExpr(ExprConstPtr baseType, ExprConstPtr *params, size_t paramsLen,
                                            int bracketCol = 0) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_TypeAnnotated;
  expr->expr.TypeAnnotated.baseType = baseType;
  expr->expr.TypeAnnotated.paramsLen = paramsLen;
  expr->expr.TypeAnnotated.params = params;
  expr->lineStart = baseType->lineStart;
  if (paramsLen > 0 && params[paramsLen - 1] != nullptr) {
    expr->lineEnd = params[paramsLen - 1]->lineEnd;
    expr->columnEnd = params[paramsLen - 1]->columnEnd;
  } else {
    expr->lineEnd = baseType->lineEnd;
    expr->columnEnd = baseType->columnEnd;
  }
  expr->columnStart = bracketCol > 0 ? bracketCol : baseType->columnStart;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeWildcardExpr(int colStart = 0, int colEnd = 0) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Wildcard;
  expr->expr.Wildcard.wildcard = true;
  expr->lineStart = 0;
  expr->lineEnd = 0;
  expr->columnStart = colStart;
  expr->columnEnd = colEnd > 0 ? colEnd : colStart + 1;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeCoExpr(ExprConstPtr call) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_Co;
  expr->expr.Co.call = call;
  expr->lineStart = call->lineStart;
  expr->lineEnd = call->lineEnd;
  expr->columnStart = call->columnStart;
  expr->columnEnd = call->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}

static inline ExprPtr MakeAnonFuncExpr(StmtConstPtr func) {
  ExprPtr expr = NewExpr();
  expr->type = ExprType_AnonFunc;
  expr->expr.AnonFunc.func = func;
  expr->lineStart = func->lineStart;
  expr->lineEnd = func->lineEnd;
  expr->columnStart = func->columnStart;
  expr->columnEnd = func->columnEnd;
  RETURN_AND_TRACE_EXPR_NODE(expr);
}
}  // namespace parser
}  // namespace lang

#endif  // __PARSER_EXPR_H__