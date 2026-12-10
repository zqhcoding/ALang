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

// textDocument/selectionRange (features/selection.cc): the chain of
// enclosing AST nodes per requested position, innermost first (LSP
// SelectionRange linked list with outer nodes as parents).

#include <utility>
#include <vector>

#include "lsp/features.h"
#include "lsp/features/feature_utils.h"
#include "lsp/jsonrpc.h"
#include "lsp/protocol.h"
#include "parser/ast_node.h"

namespace lang {
namespace lsp {

namespace {

using features::ExprSpan;
using features::Span;
using features::StmtSpan;
using jsonrpc::AddToObject;
using jsonrpc::NewObject;
using parser::ExprConstPtr;
using parser::StmtConstPtr;

struct SelNode {
  Span span;
  int endLine;
};

// A node contains the position when its line range covers the position
// line; column checks apply only on the node's first or last line.
bool NodeContains(const Span &span, int endLine, int line, int col) {
  if (line < span.line || line > endLine) {
    return false;
  }
  if (line == span.line && col < span.col) {
    return false;
  }
  if (line == endLine && col > span.col + span.len) {
    return false;
  }
  return true;
}

void CollectNodeChain(StmtConstPtr stmt, int line, int col, std::vector<SelNode> *chain);
void CollectNodeChainExpr(ExprConstPtr expr, int line, int col, std::vector<SelNode> *chain);

void CollectNodeChainFromBody(const parser::StmtConstPtr *body, size_t len, int line, int col,
                              std::vector<SelNode> *chain) {
  for (size_t i = 0; i < len; ++i) {
    CollectNodeChain(body[i], line, col, chain);
  }
}

void CollectNodeChainExpr(ExprConstPtr expr, int line, int col, std::vector<SelNode> *chain) {
  if (expr == nullptr) {
    return;
  }
  const Span span = ExprSpan(expr);
  if (NodeContains(span, expr->lineEnd, line, col)) {
    chain->push_back(SelNode{span, expr->lineEnd});
  }
  switch (expr->type) {
    case parser::ExprType_Binary:
      CollectNodeChainExpr(expr->expr.Binary.left, line, col, chain);
      CollectNodeChainExpr(expr->expr.Binary.right, line, col, chain);
      break;
    case parser::ExprType_Ternary:
      CollectNodeChainExpr(expr->expr.Ternary.condition, line, col, chain);
      CollectNodeChainExpr(expr->expr.Ternary.trueExpr, line, col, chain);
      CollectNodeChainExpr(expr->expr.Ternary.falseExpr, line, col, chain);
      break;
    case parser::ExprType_Unary:
      CollectNodeChainExpr(expr->expr.Unary.operand, line, col, chain);
      break;
    case parser::ExprType_Call:
      CollectNodeChainExpr(expr->expr.Call.function, line, col, chain);
      CollectNodeChainExpr(expr->expr.Call.list, line, col, chain);
      break;
    case parser::ExprType_Attribute:
      CollectNodeChainExpr(expr->expr.Attribute.entity, line, col, chain);
      CollectNodeChainExpr(expr->expr.Attribute.attribute, line, col, chain);
      break;
    case parser::ExprType_Subscript:
      CollectNodeChainExpr(expr->expr.Subscript.entity, line, col, chain);
      CollectNodeChainExpr(expr->expr.Subscript.index, line, col, chain);
      break;
    case parser::ExprType_List:
      for (size_t i = 0; i < expr->expr.List.len; ++i) {
        CollectNodeChainExpr(expr->expr.List.values[i], line, col, chain);
      }
      break;
    case parser::ExprType_Set:
      for (size_t i = 0; i < expr->expr.Set.len; ++i) {
        CollectNodeChainExpr(expr->expr.Set.values[i], line, col, chain);
      }
      break;
    case parser::ExprType_Dict:
      for (size_t i = 0; i < expr->expr.Dict.len; ++i) {
        CollectNodeChainExpr(expr->expr.Dict.keys[i], line, col, chain);
        CollectNodeChainExpr(expr->expr.Dict.values[i], line, col, chain);
      }
      break;
    default:
      break;
  }
}

void CollectNodeChain(StmtConstPtr stmt, int line, int col, std::vector<SelNode> *chain) {
  if (stmt == nullptr) {
    return;
  }
  const Span span = StmtSpan(stmt);
  if (NodeContains(span, stmt->lineEnd, line, col)) {
    chain->push_back(SelNode{span, stmt->lineEnd});
  }
  switch (stmt->type) {
    case parser::StmtType_Module:
      for (size_t i = 0; i < stmt->stmt.Module.len; ++i) {
        CollectNodeChain(stmt->stmt.Module.body[i], line, col, chain);
      }
      break;
    case parser::StmtType_Expr:
      CollectNodeChainExpr(stmt->stmt.Expr.value, line, col, chain);
      break;
    case parser::StmtType_Assign:
      CollectNodeChainExpr(stmt->stmt.Assign.target, line, col, chain);
      CollectNodeChainExpr(stmt->stmt.Assign.value, line, col, chain);
      break;
    case parser::StmtType_MultiAssign:
      CollectNodeChainExpr(stmt->stmt.MultiAssign.value, line, col, chain);
      break;
    case parser::StmtType_AugAssign:
      CollectNodeChainExpr(stmt->stmt.AugAssign.target, line, col, chain);
      CollectNodeChainExpr(stmt->stmt.AugAssign.value, line, col, chain);
      break;
    case parser::StmtType_Function:
    case parser::StmtType_Graph:
      CollectNodeChainExpr(stmt->stmt.Function.name, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.Function.body, stmt->stmt.Function.len, line, col, chain);
      break;
    case parser::StmtType_Class:
      CollectNodeChainExpr(stmt->stmt.Class.name, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.Class.body, stmt->stmt.Class.len, line, col, chain);
      break;
    case parser::StmtType_Property:
      CollectNodeChainExpr(stmt->stmt.Property.name, line, col, chain);
      CollectNodeChainExpr(stmt->stmt.Property.initializer, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.Property.getBody, stmt->stmt.Property.getLen, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.Property.setBody, stmt->stmt.Property.setLen, line, col, chain);
      break;
    case parser::StmtType_Block:
      CollectNodeChainFromBody(stmt->stmt.Block.body, stmt->stmt.Block.len, line, col, chain);
      break;
    case parser::StmtType_If:
      CollectNodeChainExpr(stmt->stmt.If.condition, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.If.ifBody, stmt->stmt.If.ifLen, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.If.elseBody, stmt->stmt.If.elseLen, line, col, chain);
      break;
    case parser::StmtType_For:
      CollectNodeChainExpr(stmt->stmt.For.element, line, col, chain);
      CollectNodeChainExpr(stmt->stmt.For.iterator, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.For.body, stmt->stmt.For.len, line, col, chain);
      break;
    case parser::StmtType_While:
      CollectNodeChainExpr(stmt->stmt.While.condition, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.While.body, stmt->stmt.While.len, line, col, chain);
      break;
    case parser::StmtType_Return:
      CollectNodeChainExpr(stmt->stmt.Return.value, line, col, chain);
      break;
    case parser::StmtType_Throw:
      CollectNodeChainExpr(stmt->stmt.Throw.value, line, col, chain);
      break;
    case parser::StmtType_Yield:
      CollectNodeChainExpr(stmt->stmt.Yield.value, line, col, chain);
      break;
    case parser::StmtType_StdCin:
      CollectNodeChainExpr(stmt->stmt.StdCin.value, line, col, chain);
      break;
    case parser::StmtType_StdCout:
      CollectNodeChainExpr(stmt->stmt.StdCout.value, line, col, chain);
      break;
    case parser::StmtType_Try:
      CollectNodeChainFromBody(stmt->stmt.Try.tryBody, stmt->stmt.Try.tryLen, line, col, chain);
      CollectNodeChainFromBody(stmt->stmt.Try.finallyBody, stmt->stmt.Try.finallyLen, line, col, chain);
      break;
    default:
      break;
  }
}

}  // namespace

cJSON *BuildSelectionRanges(const DocumentStore::Doc &doc, const std::vector<std::pair<int, int>> &positions,
                            frontend::CharEncoding enc) {
  frontend::LineTable lines(doc.text);
  cJSON *arr = jsonrpc::NewArray();
  for (const auto &pos : positions) {
    std::vector<SelNode> chain;
    if (doc.parse.module != nullptr) {
      CollectNodeChain(doc.parse.module, pos.first, pos.second, &chain);
    }
    // Innermost node first, outer nodes as parents; fall back to the
    // position itself when nothing matched.
    if (chain.empty()) {
      cJSON *self = NewObject();
      AddToObject(self, "range", protocol::MakeRange(lines, pos.first, pos.second, 1, enc));
      jsonrpc::AddToArray(arr, self);
      continue;
    }
    // The chain is outermost-first; the SelectionRange element is the
    // INNERMOST node with each outer node reachable through `parent`.
    cJSON *node = nullptr;
    for (auto it = chain.begin(); it != chain.end(); ++it) {
      cJSON *item = NewObject();
      AddToObject(item, "range", protocol::MakeRange(lines, it->span.line, it->span.col, it->span.len, enc));
      if (node != nullptr) {
        AddToObject(item, "parent", node);
      }
      node = item;
    }
    if (node != nullptr) {
      jsonrpc::AddToArray(arr, node);
    }
  }
  return arr;
}

}  // namespace lsp
}  // namespace lang
