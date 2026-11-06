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

// Shared private helpers for the features/*.cc modules: frontend span
// extraction and identifier lookup over the AST.

#ifndef __LSP_FEATURES_FEATURE_UTILS_H__
#define __LSP_FEATURES_FEATURE_UTILS_H__

#include <string>

#include "lsp/position.h"
#include "parser/ast_node.h"

namespace lang {
namespace lsp {
namespace features {

// Node span in the frontend convention: 1-based line, 0-based byte col,
// byte length (>= 1).
struct Span {
  int line;
  int col;
  int len;
};

inline Span NodeSpan(int lineStart, int colStart, int colEnd) {
  return Span{lineStart, colStart, colStart < colEnd ? (colEnd - colStart) : 1};
}

inline Span StmtSpan(parser::StmtConstPtr stmt) {
  return NodeSpan(stmt->lineStart, stmt->columnStart, stmt->columnEnd);
}

// Flattened declaration record (the navigation/rename foundation).
struct SymbolRecord {
  std::string name;
  int kind;
  Span span;      // full declaration
  Span nameSpan;  // the identifier itself
  std::string containerName;
  const parser::StmtNode *node;  // decl with a body (function/class/graph)
};

inline Span ExprSpan(parser::ExprConstPtr expr) {
  return NodeSpan(expr->lineStart, expr->columnStart, expr->columnEnd);
}

// Identifier text of an expression (Name nodes only).
inline const std::string *NameOf(parser::ExprConstPtr expr) {
  if (expr != nullptr && expr->type == parser::ExprType_Name) {
    return expr->expr.Name.identifier;
  }
  return nullptr;
}

// One collected definition (functions, graphs, classes) with its own row
// range, name span and class bases. The workspace index stores these per
// file so hierarchy requests about never-opened files resolve without
// parsing (the frontend AST pools are single-alive; see hierarchy.cc).
struct HierarchyRecord {
  int kind = 12;  // LSP SymbolKind (function/method/class)
  std::string name;
  int nameLine = 1;
  int nameCol = 0;
  int nameLen = 1;
  int stmtCol = 0;
  int firstLine = 1;
  int lastLine = 1;
  std::vector<std::string> bases;
};

// The flat definition walk of one parsed module. Shared with the
// workspace index's per-file snapshot.
void CollectHierarchyRecords(const parser::StmtNode *module, std::vector<HierarchyRecord> *out);

}  // namespace features
}  // namespace lsp
}  // namespace lang

#endif  // __LSP_FEATURES_FEATURE_UTILS_H__
