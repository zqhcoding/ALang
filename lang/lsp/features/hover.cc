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
// innermost enclosing declaration wins), matching the name-based
// navigation resolution; compiler-grade resolution lands with the
// analysis-mode types.

#include <string>
#include <vector>

#include "lsp/features.h"
#include "lsp/features/decl_walk.h"
#include "lsp/features/expr_text.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"

namespace lang {
namespace lsp {

namespace {

using features::DeclInfo;
using features::Span;
using frontend::CharEncoding;
using frontend::LineTable;
using jsonrpc::AddToObject;
using jsonrpc::NewObject;
using jsonrpc::NewString;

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
    features::WalkStatements(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, "",
                             features::RowRange{}, lines, &decls);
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
    const features::MemberContext member = features::MemberContextAt(doc.parse, line, byteCol);
    std::string entityType;
    if (!member.literalType.empty()) {
      entityType = features::TypeKeyForTypeText(member.literalType);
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
        entityType = features::TypeKeyForTypeText(!annotation.empty() ? annotation : inferHint);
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
      for (const std::string &docLine : features::DocCommentLines(lines, hit->declSpan.line)) {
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
