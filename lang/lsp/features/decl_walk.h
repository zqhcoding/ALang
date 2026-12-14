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

// The shared document declaration walk (features/decl_walk.h, header
// only): the flat declaration table (module level, class members,
// function bodies, params, imports) with the enclosing-scope row range
// per entry, the `#` doc-comment collector and the source
// annotation slicing. hover and completion consume the same walk so
// their views of the document cannot drift.

#ifndef __LSP_FEATURES_DECL_WALK_H__
#define __LSP_FEATURES_DECL_WALK_H__

#include <algorithm>
#include <climits>
#include <string>
#include <vector>

#include "common/corpus_hints.h"
#include "lsp/features/expr_text.h"
#include "lsp/features/feature_utils.h"
#include "lsp/position.h"

namespace lang {
namespace lsp {
namespace features {

// Inclusive row range of a declaration's enclosing scope.
struct RowRange {
  int first = 1;
  int last = INT_MAX;

  bool Contains(int line) const { return line >= first && line <= last; }
  int Width() const { return last - first; }
};

inline RowRange StmtRows(parser::StmtConstPtr stmt) {
  return RowRange{stmt->lineStart, stmt->lineEnd >= stmt->lineStart ? stmt->lineEnd : stmt->lineStart};
}

// One declaration candidate collected from the document AST.
struct DeclInfo {
  enum Kind { Fn, Graph, Class, Var, Const, Import, Param } kind = Var;
  std::string name;
  Span nameSpan{1, 0, 0};
  Span declSpan{1, 0, 0};      // full statement (the doc-comment anchor)
  RowRange scope{1, INT_MAX};  // the enclosing declaration's rows
  std::string container;       // class name for members, fn name for params
  std::string annotation;      // declared type text ("" when none)
  std::string inferHint;       // syntactic inference of the initializer
  std::string signature;       // the fn/graph parameter list text
  std::string returnType;      // declared fn return type text
  bool hasDefault = false;     // params: a default value is present
};

// The contiguous #-comment block directly above the declaration line
// (the block attaches only when no blank line separates it
// from the declaration; each line drops the leading '#' plus one
// optional blank). Returned top-down.
inline std::vector<std::string> DocCommentLines(const frontend::LineTable &lines, int declLine) {
  std::vector<std::string> out;
  int row = declLine - 2;  // 0-based row above the declaration
  while (row >= 0) {
    std::string_view text = lines.LineText(row);
    const size_t i = text.find_first_not_of(" \t");
    if (i == std::string_view::npos || text[i] != '#') {
      break;
    }
    std::string body(text.substr(i + 1));
    if (!body.empty() && (body[0] == ' ' || body[0] == '\t')) {
      body.erase(0, 1);
    }
    out.push_back(body);
    row -= 1;
  }
  std::reverse(out.begin(), out.end());
  return out;
}

// The declared type text of a type-annotation expression, sliced from
// the source ("" when there is none).
inline std::string AnnotationText(const frontend::LineTable &lines, parser::ExprConstPtr typeName) {
  if (typeName == nullptr) {
    return "";
  }
  return SpanText(lines, ExprSpan(typeName));
}

// The fn/graph parameter list text ("a, b") from the argument statements
// of either statement shape (the union members differ).
inline std::string ParamsText(parser::StmtConstPtr stmt) {
  const parser::StmtConstPtr *args = nullptr;
  size_t argsLen = 0;
  if (stmt->type == parser::StmtType_Function) {
    args = stmt->stmt.Function.args;
    argsLen = stmt->stmt.Function.argsLen;
  } else if (stmt->type == parser::StmtType_Graph) {
    args = stmt->stmt.Graph.args;
    argsLen = stmt->stmt.Graph.argsLen;
  }
  std::string s;
  for (size_t i = 0; i < argsLen; ++i) {
    const std::string name = ParamName(args[i]);
    if (name.empty()) {
      continue;
    }
    if (!s.empty()) {
      s += ", ";
    }
    s += name;
  }
  return s;
}

// Walk one statement body recursively, collecting declarations (module
// level and class members) and function parameters. `scope` is the row
// range of the enclosing declaration (module body -> whole file); the
// container names the enclosing class (members) or function (locals).
inline void WalkStatements(const parser::StmtConstPtr *body, size_t len, const std::string &container,
                           const RowRange &scope, const frontend::LineTable &lines, std::vector<DeclInfo> *out) {
  for (size_t i = 0; i < len; ++i) {
    parser::StmtConstPtr stmt = body[i];
    if (stmt == nullptr) {
      continue;
    }
    switch (stmt->type) {
      case parser::StmtType_Function:
      case parser::StmtType_Graph: {
        const bool isGraph = stmt->type == parser::StmtType_Graph;
        const parser::StmtConstPtr *args = isGraph ? stmt->stmt.Graph.args : stmt->stmt.Function.args;
        const size_t argsLen = isGraph ? stmt->stmt.Graph.argsLen : stmt->stmt.Function.argsLen;
        const parser::StmtConstPtr *fnBody = isGraph ? stmt->stmt.Graph.body : stmt->stmt.Function.body;
        const size_t fnBodyLen = isGraph ? stmt->stmt.Graph.len : stmt->stmt.Function.len;
        parser::ExprConstPtr nameExpr = isGraph ? stmt->stmt.Graph.name : stmt->stmt.Function.name;
        DeclInfo d;
        d.kind = isGraph ? DeclInfo::Graph : DeclInfo::Fn;
        const std::string *name = NameOf(nameExpr);
        if (name != nullptr) {
          d.name = *name;
          d.nameSpan = ExprSpan(nameExpr);
        }
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        d.container = container;
        d.signature = ParamsText(stmt);
        d.returnType = isGraph ? "" : AnnotationText(lines, stmt->stmt.Function.returnType);
        const RowRange fnScope = StmtRows(stmt);
        for (size_t a = 0; a < argsLen; ++a) {
          parser::StmtConstPtr arg = args[a];
          DeclInfo p;
          p.kind = DeclInfo::Param;
          p.name = ParamName(arg);
          if (p.name.empty()) {
            continue;
          }
          p.container = d.name;
          p.nameSpan =
            arg->type == parser::StmtType_Assign ? ExprSpan(arg->stmt.Assign.target) : ExprSpan(arg->stmt.Expr.value);
          p.declSpan = StmtSpan(arg);
          p.scope = fnScope;
          if (arg->type == parser::StmtType_Assign) {
            p.hasDefault = arg->stmt.Assign.value != nullptr;
            p.inferHint = InferExprTypeText(arg->stmt.Assign.value);
          }
          out->push_back(std::move(p));
        }
        // The nested walk also sees the function body: declarations
        // inside bodies hover through the same name-based table, with
        // the function as their container.
        WalkStatements(fnBody, fnBodyLen, d.name, fnScope, lines, out);
        out->push_back(std::move(d));
        break;
      }
      case parser::StmtType_Property: {
        DeclInfo d;
        d.kind = DeclInfo::Var;
        const std::string *name = NameOf(stmt->stmt.Property.name);
        if (name != nullptr) {
          d.name = *name;
          d.nameSpan = ExprSpan(stmt->stmt.Property.name);
        }
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        d.container = container;
        const RowRange propScope = StmtRows(stmt);
        WalkStatements(stmt->stmt.Property.getBody, stmt->stmt.Property.getLen, d.name, propScope, lines, out);
        WalkStatements(stmt->stmt.Property.setBody, stmt->stmt.Property.setLen, d.name, propScope, lines, out);
        out->push_back(std::move(d));
        break;
      }
      case parser::StmtType_Class: {
        DeclInfo d;
        d.kind = DeclInfo::Class;
        const std::string *name = NameOf(stmt->stmt.Class.name);
        if (name != nullptr) {
          d.name = *name;
          d.nameSpan = ExprSpan(stmt->stmt.Class.name);
        }
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        d.container = container;
        const RowRange classScope = StmtRows(stmt);
        WalkStatements(stmt->stmt.Class.body, stmt->stmt.Class.len, d.name, classScope, lines, out);
        out->push_back(std::move(d));
        break;
      }
      case parser::StmtType_Assign: {
        const std::string *name = NameOf(stmt->stmt.Assign.target);
        if (name == nullptr) {
          break;
        }
        DeclInfo d;
        d.kind = stmt->stmt.Assign.isConst ? DeclInfo::Const : DeclInfo::Var;
        d.name = *name;
        d.nameSpan = ExprSpan(stmt->stmt.Assign.target);
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        d.container = container;
        d.annotation = AnnotationText(lines, stmt->stmt.Assign.typeName);
        d.inferHint = InferExprTypeText(stmt->stmt.Assign.value);
        out->push_back(std::move(d));
        break;
      }
      case parser::StmtType_TypeDecl: {
        const std::string *name = NameOf(stmt->stmt.TypeDecl.name);
        if (name == nullptr) {
          break;
        }
        DeclInfo d;
        d.kind = stmt->stmt.TypeDecl.isConst ? DeclInfo::Const : DeclInfo::Var;
        d.name = *name;
        d.nameSpan = ExprSpan(stmt->stmt.TypeDecl.name);
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        d.container = container;
        d.annotation = AnnotationText(lines, stmt->stmt.TypeDecl.typeName);
        out->push_back(std::move(d));
        break;
      }
      case parser::StmtType_Import: {
        const std::string *name = NameOf(stmt->stmt.Import.moduleName);
        if (name == nullptr) {
          break;
        }
        DeclInfo d;
        d.kind = DeclInfo::Import;
        d.name = *name;
        d.nameSpan = ExprSpan(stmt->stmt.Import.moduleName);
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        const std::string *alias = NameOf(stmt->stmt.Import.alias);
        if (alias != nullptr) {
          DeclInfo a = d;
          a.name = *alias;
          a.nameSpan = ExprSpan(stmt->stmt.Import.alias);
          out->push_back(std::move(a));
        }
        out->push_back(std::move(d));
        break;
      }
      case parser::StmtType_If: {
        WalkStatements(stmt->stmt.If.ifBody, stmt->stmt.If.ifLen, container, scope, lines, out);
        WalkStatements(stmt->stmt.If.elseBody, stmt->stmt.If.elseLen, container, scope, lines, out);
        break;
      }
      case parser::StmtType_While: {
        WalkStatements(stmt->stmt.While.body, stmt->stmt.While.len, container, scope, lines, out);
        break;
      }
      case parser::StmtType_For: {
        WalkStatements(stmt->stmt.For.body, stmt->stmt.For.len, container, scope, lines, out);
        break;
      }
      case parser::StmtType_Try: {
        WalkStatements(stmt->stmt.Try.tryBody, stmt->stmt.Try.tryLen, container, scope, lines, out);
        for (size_t c = 0; c < stmt->stmt.Try.catchCount; ++c) {
          WalkStatements(stmt->stmt.Try.catchBodies[c], stmt->stmt.Try.catchBodyLens[c], container, scope, lines, out);
        }
        WalkStatements(stmt->stmt.Try.finallyBody, stmt->stmt.Try.finallyLen, container, scope, lines, out);
        break;
      }
      case parser::StmtType_Block: {
        WalkStatements(stmt->stmt.Block.body, stmt->stmt.Block.len, container, scope, lines, out);
        break;
      }
      case parser::StmtType_Expr: {
        // A lone identifier on its own line is a bare-name declaration (the
        // statement the compiler treats as a declaration): report it as a
        // variable with no initializer. Cross-language trap names stay
        // reads (the compiler compiles them as reads so the runtime guiding
        // errors fire), and `void` is not a name declaration.
        if (stmt->stmt.Expr.value == nullptr || stmt->stmt.Expr.value->type != parser::ExprType_Name) {
          break;
        }
        const std::string *name = NameOf(stmt->stmt.Expr.value);
        if (name == nullptr || *name == "void") {
          break;
        }
        bool corpusTrap = false;
        for (const auto &hint : common::kCorpusHints) {
          if (*name == hint.name) {
            corpusTrap = true;
            break;
          }
        }
        if (corpusTrap) {
          break;
        }
        DeclInfo d;
        d.kind = DeclInfo::Var;
        d.name = *name;
        d.nameSpan = ExprSpan(stmt->stmt.Expr.value);
        d.declSpan = StmtSpan(stmt);
        d.scope = scope;
        d.container = container;
        out->push_back(std::move(d));
        break;
      }
      default:
        break;
    }
  }
}

}  // namespace features
}  // namespace lsp
}  // namespace lang

#endif  // __LSP_FEATURES_DECL_WALK_H__
