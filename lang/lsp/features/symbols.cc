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

// textDocument/documentSymbol (features/symbols.cc): hierarchical symbols
// of one document (module -> decls -> class members).

#include <string>
#include <vector>

#include "common/corpus_hints.h"
#include "lsp/features.h"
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
using jsonrpc::NewArray;
using jsonrpc::NewInt;
using jsonrpc::NewObject;
using jsonrpc::NewString;
using parser::StmtConstPtr;

using SymbolRecord = features::SymbolRecord;

void CollectClassMembers(StmtConstPtr cls, const std::string &className, std::vector<SymbolRecord> *out) {
  const auto &classStmt = cls->stmt.Class;
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr member = classStmt.body[i];
    if (member == nullptr) {
      continue;
    }
    if (member->type == parser::StmtType_Function) {
      const std::string *name = NameOf(member->stmt.Function.name);
      SymbolRecord rec;
      rec.name = name != nullptr ? *name : "<method>";
      rec.kind = protocol::kSymbolKindMethod;
      rec.span = StmtSpan(member);
      const Span ns = ExprSpan(member->stmt.Function.name);
      rec.nameSpan = name != nullptr ? ns : rec.span;
      rec.containerName = className;
      rec.node = member;
      out->push_back(std::move(rec));
    } else if (member->type == parser::StmtType_Assign) {
      const std::string *name = NameOf(member->stmt.Assign.target);
      if (name == nullptr) {
        continue;
      }
      SymbolRecord rec;
      rec.name = *name;
      rec.kind = protocol::kSymbolKindField;
      rec.span = StmtSpan(member);
      rec.nameSpan = ExprSpan(member->stmt.Assign.target);
      rec.containerName = className;
      rec.node = nullptr;
      out->push_back(std::move(rec));
    }
  }
}

void CollectStatements(const parser::StmtConstPtr *body, size_t len, const std::string &container,
                       std::vector<SymbolRecord> *out) {
  for (size_t i = 0; i < len; ++i) {
    StmtConstPtr stmt = body[i];
    if (stmt == nullptr) {
      continue;
    }
    switch (stmt->type) {
      case parser::StmtType_Function:
      case parser::StmtType_Graph: {
        SymbolRecord rec;
        const std::string *name = NameOf(stmt->stmt.Function.name);
        rec.name = name != nullptr ? *name : "<anonymous>";
        rec.kind = protocol::kSymbolKindFunction;
        rec.span = StmtSpan(stmt);
        const Span ns = ExprSpan(stmt->stmt.Function.name);
        rec.nameSpan = name != nullptr ? ns : rec.span;
        rec.containerName = container;
        rec.node = stmt;
        out->push_back(std::move(rec));
        break;
      }
      case parser::StmtType_Class: {
        SymbolRecord rec;
        const std::string *name = NameOf(stmt->stmt.Class.name);
        rec.name = name != nullptr ? *name : "<class>";
        rec.kind = protocol::kSymbolKindClass;
        rec.span = StmtSpan(stmt);
        const Span ns = ExprSpan(stmt->stmt.Class.name);
        rec.nameSpan = name != nullptr ? ns : rec.span;
        rec.containerName = container;
        rec.node = stmt;
        out->push_back(std::move(rec));
        break;
      }
      case parser::StmtType_Property: {
        SymbolRecord rec;
        const std::string *name = NameOf(stmt->stmt.Property.name);
        rec.name = name != nullptr ? *name : "<property>";
        rec.kind = protocol::kSymbolKindProperty;
        rec.span = StmtSpan(stmt);
        const Span ns = ExprSpan(stmt->stmt.Property.name);
        rec.nameSpan = name != nullptr ? ns : rec.span;
        rec.containerName = container;
        rec.node = stmt;
        out->push_back(std::move(rec));
        break;
      }
      case parser::StmtType_Assign: {
        const std::string *name = NameOf(stmt->stmt.Assign.target);
        if (name == nullptr) {
          break;
        }
        SymbolRecord rec;
        rec.name = *name;
        rec.kind = stmt->stmt.Assign.isConst ? protocol::kSymbolKindConstant : protocol::kSymbolKindVariable;
        rec.span = StmtSpan(stmt);
        rec.nameSpan = ExprSpan(stmt->stmt.Assign.target);
        rec.containerName = container;
        rec.node = nullptr;
        out->push_back(std::move(rec));
        break;
      }
      case parser::StmtType_TypeDecl: {
        const std::string *name = NameOf(stmt->stmt.TypeDecl.name);
        if (name == nullptr) {
          break;
        }
        SymbolRecord rec;
        rec.name = *name;
        rec.kind = stmt->stmt.TypeDecl.isConst ? protocol::kSymbolKindConstant : protocol::kSymbolKindVariable;
        rec.span = StmtSpan(stmt);
        rec.nameSpan = ExprSpan(stmt->stmt.TypeDecl.name);
        rec.containerName = container;
        rec.node = nullptr;
        out->push_back(std::move(rec));
        break;
      }
      case parser::StmtType_Import: {
        const std::string *name = NameOf(stmt->stmt.Import.moduleName);
        if (name == nullptr) {
          break;
        }
        SymbolRecord rec;
        rec.name = *name;
        rec.kind = protocol::kSymbolKindModule;
        rec.span = StmtSpan(stmt);
        rec.nameSpan = ExprSpan(stmt->stmt.Import.moduleName);
        rec.containerName = container;
        rec.node = nullptr;
        out->push_back(std::move(rec));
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
        SymbolRecord rec;
        rec.name = *name;
        rec.kind = protocol::kSymbolKindVariable;
        rec.span = StmtSpan(stmt);
        rec.nameSpan = ExprSpan(stmt->stmt.Expr.value);
        rec.containerName = container;
        rec.node = nullptr;
        out->push_back(std::move(rec));
        break;
      }
      default:
        break;
    }
  }
}

cJSON *SymbolRecordToJson(const SymbolRecord &rec, const LineTable &lines, CharEncoding enc, bool hierarchical) {
  cJSON *sym = NewObject();
  AddToObject(sym, "name", NewString(rec.name.c_str()));
  AddToObject(sym, "kind", NewInt(rec.kind));
  AddToObject(sym, "range", protocol::MakeRange(lines, rec.span.line, rec.span.col, rec.span.len, enc));
  AddToObject(sym, "selectionRange",
              protocol::MakeRange(lines, rec.nameSpan.line, rec.nameSpan.col, rec.nameSpan.len, enc));
  if (!hierarchical) {
    if (!rec.containerName.empty()) {
      AddToObject(sym, "containerName", NewString(rec.containerName.c_str()));
    }
    return sym;
  }
  // Hierarchical: classes nest their members.
  if (rec.node != nullptr && rec.node->type == parser::StmtType_Class) {
    std::vector<SymbolRecord> members;
    CollectClassMembers(rec.node, rec.name, &members);
    cJSON *children = NewArray();
    for (const auto &m : members) {
      jsonrpc::AddToArray(children, SymbolRecordToJson(m, lines, enc, hierarchical));
    }
    if (cJSON_GetArraySize(children) > 0) {
      AddToObject(sym, "children", children);
    } else {
      cJSON_Delete(children);
    }
  }
  return sym;
}

}  // namespace

cJSON *BuildDocumentSymbols(const DocumentStore::Doc &doc, CharEncoding enc) {
  LineTable lines(doc.text);
  std::vector<SymbolRecord> records;
  if (doc.parse.module != nullptr) {
    CollectStatements(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, "", &records);
  }
  cJSON *arr = NewArray();
  for (const auto &rec : records) {
    jsonrpc::AddToArray(arr, SymbolRecordToJson(rec, lines, enc, /*hierarchical=*/true));
  }
  return arr;
}

void CollectSymbolRecords(const DocumentStore::Doc &doc, std::vector<SymbolRecord> *out) {
  if (doc.parse.module != nullptr) {
    CollectStatements(doc.parse.module->stmt.Module.body, doc.parse.module->stmt.Module.len, "", out);
  }
}

// Module-level variant for callers holding a bare parse (the workspace
// index walks files that are not open documents).
void CollectModuleSymbolRecords(const parser::StmtNode *module, std::vector<SymbolRecord> *out) {
  if (module == nullptr || module->type != parser::StmtType_Module) {
    return;
  }
  CollectStatements(module->stmt.Module.body, module->stmt.Module.len, "", out);
}

}  // namespace lsp
}  // namespace lang
