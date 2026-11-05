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

// Source-slicing and syntactic type-summary helpers shared by the hover,
// completion and signature features. The type summary is deliberately
// shallow (literal shapes, homogeneous containers, numeric/string
// promotion, callee names): it answers what the AST itself shows without
// a compile. The compiler-grade analysis recording supersedes it where
// the M5 analysis mode has spoken.

#ifndef __LSP_FEATURES_EXPR_TEXT_H__
#define __LSP_FEATURES_EXPR_TEXT_H__

#include <string>

#include "lsp/features/feature_utils.h"
#include "lsp/position.h"

namespace lang {
namespace lsp {
namespace features {

// Source text of one span (1-based line, 0-based byte col, byte length).
inline std::string SpanText(const frontend::LineTable &lines, const Span &sp) {
  if (sp.line < 1 || sp.line > lines.LineCount()) {
    return "";
  }
  std::string_view text = lines.LineText(sp.line - 1);
  if (sp.col < 0 || sp.col >= static_cast<int>(text.size())) {
    return "";
  }
  int len = sp.len;
  if (sp.col + len > static_cast<int>(text.size())) {
    len = static_cast<int>(text.size()) - sp.col;
  }
  if (len <= 0) {
    return "";
  }
  return std::string(text.substr(sp.col, len));
}

// The plain type name of a scalar literal kind ("" for containers and
// other kinds that carry no type of their own).
inline std::string LiteralTypeName(LtId kind) {
  switch (kind) {
    case LiteralId_int:
      return "int";
    case LiteralId_float:
      return "float";
    case LiteralId_bool:
      return "bool";
    case LiteralId_str:
    case LiteralId_fstr:
      return "str";
    case LiteralId_bytes:
      return "bytes";
    default:
      return "";
  }
}

// The identifier text of a Name expression ("" otherwise).
inline std::string NameText(parser::ExprConstPtr expr) {
  const std::string *id = NameOf(expr);
  return id != nullptr ? *id : "";
}

// Syntactic type summary of an expression ("" = unknown). Depth-bounded
// so pathological trees cannot recurse unbounded. Declared before the
// homogeneous-container helper below (the template body calls it).
inline std::string InferExprTypeText(parser::ExprConstPtr expr, int depth = 0);

// Homogeneous element type of a container literal: the first element's
// inference when every element agrees, "" otherwise.
template <typename GetElement>
std::string HomogeneousParam(size_t len, GetElement get, int depth) {
  std::string first;
  for (size_t i = 0; i < len; ++i) {
    std::string t = InferExprTypeText(get(i), depth + 1);
    if (t.empty()) {
      return "";
    }
    if (i == 0) {
      first = t;
    } else if (t != first) {
      return "";
    }
  }
  return first;
}

inline std::string InferExprTypeText(parser::ExprConstPtr expr, int depth) {
  if (expr == nullptr || depth > 8) {
    return "";
  }
  switch (expr->type) {
    case parser::ExprType_Literal:
      return LiteralTypeName(expr->expr.Literal.kind);
    case parser::ExprType_List: {
      const std::string elem =
        HomogeneousParam(expr->expr.List.len, [&](size_t i) { return expr->expr.List.values[i]; }, depth);
      return elem.empty() ? "list" : "list[" + elem + "]";
    }
    case parser::ExprType_Set: {
      const std::string elem =
        HomogeneousParam(expr->expr.Set.len, [&](size_t i) { return expr->expr.Set.values[i]; }, depth);
      return elem.empty() ? "set" : "set[" + elem + "]";
    }
    case parser::ExprType_Dict: {
      if (expr->expr.Dict.len == 0) {
        return "dict";
      }
      std::string keyType;
      std::string valType;
      bool same = true;
      for (size_t i = 0; i < expr->expr.Dict.len; ++i) {
        std::string k = InferExprTypeText(expr->expr.Dict.keys[i], depth + 1);
        std::string v = InferExprTypeText(expr->expr.Dict.values[i], depth + 1);
        if (k.empty() || v.empty() || (i > 0 && (k != keyType || v != valType))) {
          same = false;
          break;
        }
        keyType = k;
        valType = v;
      }
      return same ? "dict[" + keyType + ", " + valType + "]" : "dict";
    }
    case parser::ExprType_Binary: {
      const OpId op = expr->expr.Binary.op;
      if (op == OpId_Equal || op == OpId_NotEqual || op == OpId_GreaterThan || op == OpId_LessThan ||
          op == OpId_GreaterEqual || op == OpId_LessEqual || op == OpId_LogicalOr || op == OpId_LogicalAnd) {
        return "bool";
      }
      const std::string l = InferExprTypeText(expr->expr.Binary.left, depth + 1);
      const std::string r = InferExprTypeText(expr->expr.Binary.right, depth + 1);
      if (op == OpId_Add && l == "str" && r == "str") {
        return "str";
      }
      if (l == "int" && r == "int" && (op == OpId_Add || op == OpId_Sub || op == OpId_Mul || op == OpId_Mod)) {
        return "int";
      }
      if ((l == "float" || r == "float") && (l == "int" || l == "float") && (r == "int" || r == "float") &&
          (op == OpId_Add || op == OpId_Sub || op == OpId_Mul || op == OpId_Div)) {
        return "float";
      }
      return "";
    }
    case parser::ExprType_Unary:
      if (expr->expr.Unary.op == OpId_LogicalNot) {
        return "bool";
      }
      return InferExprTypeText(expr->expr.Unary.operand, depth + 1);
    case parser::ExprType_Ternary: {
      const std::string t = InferExprTypeText(expr->expr.Ternary.trueExpr, depth + 1);
      const std::string f = InferExprTypeText(expr->expr.Ternary.falseExpr, depth + 1);
      return (t == f) ? t : "";
    }
    case parser::ExprType_Call: {
      std::string callee = NameText(expr->expr.Call.function);
      if (callee.empty() && expr->expr.Call.function != nullptr &&
          expr->expr.Call.function->type == parser::ExprType_Attribute) {
        callee = NameText(expr->expr.Call.function->expr.Attribute.attribute);
      }
      return callee.empty() ? "" : callee + "()";
    }
    case parser::ExprType_AnonFunc:
      return "fn";
    default:
      return "";
  }
}

// The parameter name of one function-argument statement (the parser
// stores args as an Assign-with-default or a bare name expression).
inline std::string ParamName(parser::StmtConstPtr arg) {
  if (arg == nullptr) {
    return "";
  }
  if (arg->type == parser::StmtType_Assign) {
    return NameText(arg->stmt.Assign.target);
  }
  if (arg->type == parser::StmtType_Expr) {
    return NameText(arg->stmt.Expr.value);
  }
  return "";
}

}  // namespace features
}  // namespace lsp
}  // namespace lang

#endif  // __LSP_FEATURES_EXPR_TEXT_H__
