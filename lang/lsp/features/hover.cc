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

// textDocument/hover (features/hover.cc): the identifier at the position
// resolves to the declaration form (annotation, initializer inference,
// function signature, module import) plus the attached `#` doc-comment
// block (SPEC 1.3). Stub knowledge (native modules, stdlib sources,
// intrinsics, builtin methods) answers names the document does not
// declare, including member access on imported modules and on typed
// receivers. Resolution is name-based with a row-scope heuristic (the
// innermost enclosing declaration wins), matching the M3 navigation v1;
// compiler-grade resolution lands with the analysis-mode types (M5).

#include <climits>
#include <string>
#include <vector>

#include "lsp/features.h"
#include "lsp/features/expr_text.h"
#include "lsp/features/feature_utils.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

namespace {

using features::ExprSpan;
using features::NameOf;
using features::Span;
using features::StmtSpan;
using frontend::CharEncoding;
using frontend::LineTable;
using jsonrpc::AddToObject;
using jsonrpc::NewObject;
using jsonrpc::NewString;
using parser::ExprConstPtr;
using parser::StmtConstPtr;

// Inclusive row range of a declaration's enclosing scope.
struct RowRange {
  int first = 1;
  int last = INT_MAX;

  bool Contains(int line) const { return line >= first && line <= last; }
  int Width() const { return last - first; }
};

RowRange StmtRows(parser::StmtConstPtr stmt) {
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
// (SPEC 1.3: the block attaches only when no blank line separates it
// from the declaration; each line drops the leading '#' plus one
// optional blank). Returned top-down.
std::vector<std::string> DocCommentLines(const LineTable &lines, int declLine) {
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

std::string AnnotationText(const LineTable &lines, ExprConstPtr typeName) {
  if (typeName == nullptr) {
    return "";
  }
  return features::SpanText(lines, ExprSpan(typeName));
}

// The fn/graph parameter list text ("a, b") from the argument statements
// of either statement shape (the union members differ).
std::string ParamsText(StmtConstPtr stmt) {
  const StmtConstPtr *args = nullptr;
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
    const std::string name = features::ParamName(args[i]);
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
// range of the enclosing declaration (module body -> whole file).
void WalkStatements(const StmtConstPtr *body, size_t len, const std::string &container, const RowRange &scope,
                    const LineTable &lines, std::vector<DeclInfo> *out) {
  for (size_t i = 0; i < len; ++i) {
    StmtConstPtr stmt = body[i];
    if (stmt == nullptr) {
      continue;
    }
    switch (stmt->type) {
      case parser::StmtType_Function:
      case parser::StmtType_Graph: {
        const bool isGraph = stmt->type == parser::StmtType_Graph;
        const StmtConstPtr *args = isGraph ? stmt->stmt.Graph.args : stmt->stmt.Function.args;
        const size_t argsLen = isGraph ? stmt->stmt.Graph.argsLen : stmt->stmt.Function.argsLen;
        const StmtConstPtr *body = isGraph ? stmt->stmt.Graph.body : stmt->stmt.Function.body;
        const size_t bodyLen = isGraph ? stmt->stmt.Graph.len : stmt->stmt.Function.len;
        ExprConstPtr nameExpr = isGraph ? stmt->stmt.Graph.name : stmt->stmt.Function.name;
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
          StmtConstPtr arg = args[a];
          DeclInfo p;
          p.kind = DeclInfo::Param;
          p.name = features::ParamName(arg);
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
            p.inferHint = features::InferExprTypeText(arg->stmt.Assign.value);
          }
          out->push_back(std::move(p));
        }
        // The nested walk also sees the function body: declarations
        // inside bodies hover through the same name-based table, with
        // the function as their container.
        WalkStatements(body, bodyLen, d.name, fnScope, lines, out);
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
        d.inferHint = features::InferExprTypeText(stmt->stmt.Assign.value);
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
      default:
        break;
    }
  }
}

// The hover signature line for one declaration.
std::string DescribeDecl(const DeclInfo &d) {
  switch (d.kind) {
    case DeclInfo::Fn: {
      std::string s = "fn " + d.name + "(" + d.signature + ")";
      if (!d.returnType.empty()) {
        s += " -> " + d.returnType;
      }
      return s;
    }
    case DeclInfo::Graph:
      return "graph " + d.name + "(" + d.signature + ")";
    case DeclInfo::Class:
      return "class " + d.name;
    case DeclInfo::Import:
      return "module " + d.name;
    case DeclInfo::Param: {
      std::string s = "param " + d.name;
      if (!d.annotation.empty()) {
        s += ": " + d.annotation;
      } else if (!d.inferHint.empty()) {
        s += " = " + d.inferHint;
      }
      return s;
    }
    case DeclInfo::Const:
    case DeclInfo::Var: {
      std::string s = d.kind == DeclInfo::Const ? "const " : "";
      s += d.name;
      if (!d.annotation.empty()) {
        s += ": " + d.annotation;
      } else if (!d.inferHint.empty()) {
        s += " = " + d.inferHint;
      }
      if (!d.container.empty()) {
        s += "  (in " + d.container + ")";
      }
      return s;
    }
  }
  return d.name;
}

// The stub hover line for one manifest entry: the signature when the
// manifest carries argument names, the plain form otherwise.
std::string DescribeStubEntry(const IndexEntry &e) {
  std::string s;
  if (e.kind == protocol::kSymbolKindClass) {
    s = "class " + e.name;
  } else if (e.kind == protocol::kSymbolKindMethod) {
    s = "method " + e.name;
  } else {
    s = "fn " + e.name + "(";
    for (size_t i = 0; i < e.argNames.size(); ++i) {
      if (i > 0) {
        s += ", ";
      }
      s += e.argNames[i];
    }
    if (e.argCount >= 0 && static_cast<size_t>(e.argCount) != e.argNames.size()) {
      if (!e.argNames.empty()) {
        s += ", ";
      }
      s += "...";
    }
    s += ")";
  }
  if (!e.containerName.empty()) {
    s += "  (" + e.containerName + ")";
  }
  return s;
}

// The member-access context of the hovered word: the receiver's name (an
// identifier before the dot) or its literal type when the receiver is a
// literal.
struct MemberContext {
  std::string entityName;
  std::string literalType;
};

MemberContext MemberContextAt(const frontend::ParseOutcome &parse, int line, int byteCol) {
  MemberContext ctx;
  if (parse.tokens == nullptr) {
    return ctx;
  }
  const auto &tokens = *parse.tokens;
  ssize_t hit = -1;
  for (size_t i = 0; i < tokens.size(); ++i) {
    const auto &tok = tokens[i];
    if (tok.lineStart == line && byteCol >= tok.columnStart && byteCol < tok.columnEnd) {
      hit = static_cast<ssize_t>(i);
      break;
    }
  }
  if (hit < 2) {
    return ctx;
  }
  // The nearest non-space token left of the word must be a dot on the
  // same line for the word to be a member access.
  ssize_t dot = -1;
  for (ssize_t i = hit - 1; i >= 0; --i) {
    const auto &tok = tokens[i];
    if (tok.type == lexer::TokenType_Separator) {
      if (tok.data.sp == lexer::SpId_Space || tok.data.sp == lexer::SpId_Tab) {
        continue;
      }
      if (tok.data.sp == lexer::SpId_Dot && tok.lineStart == line) {
        dot = i;
      }
      break;
    }
    break;
  }
  if (dot < 1) {
    return ctx;
  }
  for (ssize_t i = dot - 1; i >= 0; --i) {
    const auto &tok = tokens[i];
    if (tok.type == lexer::TokenType_Separator &&
        (tok.data.sp == lexer::SpId_Space || tok.data.sp == lexer::SpId_Tab)) {
      continue;
    }
    if (tok.type == lexer::TokenType_Identifier) {
      ctx.entityName = tok.name;
    } else if (tok.type == lexer::TokenType_Literal) {
      ctx.literalType = features::LiteralTypeName(tok.data.lt);
    }
    break;
  }
  return ctx;
}

// The builtins.json type key for a declared/inferred type text ("str"
// annotates strings; the manifest groups methods under "string").
std::string TypeKeyForTypeText(const std::string &t) {
  if (t == "str") {
    return "string";
  }
  if (t == "list" || t == "dict" || t == "set" || t == "bytes") {
    return t;
  }
  return "";
}

}  // namespace

cJSON *BuildHover(const DocumentStore::Doc &doc, int line, int byteCol, const WorkspaceIndex &index, CharEncoding enc) {
  const LineTable lines(doc.text);
  const Span word = WordSpanAt(lines, line, byteCol);
  if (word.len <= 0) {
    return nullptr;
  }
  const std::string wordText = features::SpanText(lines, word);
  if (wordText.empty()) {
    return nullptr;
  }

  std::vector<DeclInfo> decls;
  if (doc.parse.module != nullptr) {
    WalkStatements(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, "", RowRange{}, lines,
                   &decls);
  }

  // (1) The declaration the position sits on.
  const DeclInfo *hit = nullptr;
  for (const auto &d : decls) {
    if (d.name == wordText && SpanContainsPos(d.nameSpan, line, byteCol)) {
      hit = &d;
      break;
    }
  }
  // (2) Same name inside an enclosing scope: the innermost scope wins
  // (a function-local declaration or in-scope param beats a module-level
  // one).
  if (hit == nullptr) {
    for (const auto &d : decls) {
      if (d.name != wordText || !d.scope.Contains(line)) {
        continue;
      }
      if (hit == nullptr || d.scope.Width() < hit->scope.Width()) {
        hit = &d;
      }
    }
  }
  // (3) Any declaration of the name (name-based fallback).
  if (hit == nullptr) {
    for (const auto &d : decls) {
      if (d.name == wordText) {
        hit = &d;
        break;
      }
    }
  }

  // (4) Member access answers from the stub manifests: module members
  // through the imported module name, methods through the receiver's
  // declared/inferred type.
  std::string stubLine;
  if (hit == nullptr) {
    const MemberContext member = MemberContextAt(doc.parse, line, byteCol);
    std::string entityType;
    if (!member.literalType.empty()) {
      entityType = TypeKeyForTypeText(member.literalType);
    } else if (!member.entityName.empty()) {
      bool entityIsModule = false;
      std::string annotation;
      std::string inferHint;
      for (const auto &d : decls) {
        if (d.name != member.entityName) {
          continue;
        }
        if (d.kind == DeclInfo::Import) {
          entityIsModule = true;
          break;
        }
        if ((d.kind == DeclInfo::Var || d.kind == DeclInfo::Const || d.kind == DeclInfo::Param) &&
            d.scope.Contains(line)) {
          if (annotation.empty()) {
            annotation = d.annotation;
          }
          if (inferHint.empty()) {
            inferHint = d.inferHint;
          }
        }
      }
      if (entityIsModule) {
        // The module's own functions/classes: containerName matches the
        // module name in the modules.json / stdlib.json manifests.
        for (const auto &e : index.ExactStubs(wordText)) {
          if (e.kind != protocol::kSymbolKindMethod && e.containerName == member.entityName) {
            stubLine = DescribeStubEntry(e);
            break;
          }
        }
      } else {
        entityType = TypeKeyForTypeText(!annotation.empty() ? annotation : inferHint);
      }
    }
    if (stubLine.empty() && !entityType.empty()) {
      for (const auto &e : index.ExactStubs(wordText)) {
        if (e.kind == protocol::kSymbolKindMethod && e.containerName == entityType) {
          stubLine = DescribeStubEntry(e);
          break;
        }
      }
    }
  }

  // (5) Bare stub knowledge: intrinsics, module/global functions and
  // builtin methods the document never declares.
  if (hit == nullptr && stubLine.empty()) {
    const std::vector<IndexEntry> stubs = index.ExactStubs(wordText);
    for (const auto &e : stubs) {
      if (e.kind != protocol::kSymbolKindMethod) {
        stubLine = DescribeStubEntry(e);
        break;
      }
    }
    if (stubLine.empty() && !stubs.empty()) {
      stubLine = DescribeStubEntry(stubs[0]);
    }
  }

  std::string text;
  if (hit != nullptr) {
    text = DescribeDecl(*hit);
    // Doc comments attach to declarations only (a param shares its
    // signature line with the function, whose doc block is not the
    // param's).
    if (hit->kind != DeclInfo::Param) {
      for (const std::string &docLine : DocCommentLines(lines, hit->declSpan.line)) {
        text += "\n" + docLine;
      }
    }
  } else if (!stubLine.empty()) {
    text = stubLine;
  } else {
    return nullptr;
  }

  cJSON *contents = NewObject();
  AddToObject(contents, "kind", NewString("plaintext"));
  AddToObject(contents, "value", NewString(text.c_str()));
  cJSON *result = NewObject();
  AddToObject(result, "contents", contents);
  AddToObject(result, "range", protocol::MakeRange(lines, word.line, word.col, word.len, enc));
  return result;
}

}  // namespace lsp
}  // namespace lang
