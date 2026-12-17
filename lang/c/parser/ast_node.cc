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

#include "parser/ast_node.h"

#include <vector>

#include "common/common.h"

namespace lang {
namespace parser {
// Expr pool. Per-thread: two compile paths (module import/reload and eval)
// can run on different workers concurrently, and a shared pool would race on
// the node vector and the ClearExprPool sweep. Compilation is a per-thread
// activity, so each thread owns its pool; the Clear calls after a parse
// release only that thread's nodes.
//
// The pool OBJECT owns the node release: its destructor frees every node
// while the node vector is still alive, and the vector frees its own buffer
// afterwards. A plain thread_local vector plus a static-storage cleaner
// cannot express this order - at process exit glibc runs the vector's
// destructor before the cleaner, so the cleaner iterated a freed buffer
// (heap-use-after-free on Linux whenever a fatal error left nodes pooled).
namespace {
struct ExprNodePool {
  std::vector<ExprPtr> nodes;
  ~ExprNodePool() { FreeAll(); }
  void FreeAll() {
    for (ExprPtr expr : nodes) {
      if (expr->type == ExprType_Name && expr->expr.Name.identifier != nullptr) {
        delete expr->expr.Name.identifier;
        expr->expr.Name.identifier = nullptr;
      }
      ClearExprListMemory(expr);
      free(expr);
    }
    nodes.clear();
  }
};
}  // namespace

static thread_local ExprNodePool gExprPool;

ExprPtr NewExpr() {
  // calloc, not malloc: nodes come from a reused pool, and the struct field
  // defaults ({nullptr}/{false}) do NOT apply to reused memory - stale pool
  // bytes have produced garbage flags (e.g. a plain assignment reading
  // isConst as true) with layout-sensitive build configurations.
  (void)gExprPool.nodes.emplace_back((ExprPtr)calloc(1, sizeof(Expr)));
  return gExprPool.nodes.back();
}

void ClearExprListMemory(ExprPtr expr) {
  if (expr->type == ExprType_List && expr->expr.List.len != 0 && expr->expr.List.values != nullptr) {
    free(expr->expr.List.values);
    expr->expr.List.values = nullptr;
    expr->expr.List.len = 0;
  }
  if (expr->type == ExprType_Dict && expr->expr.Dict.len != 0) {
    if (expr->expr.Dict.keys != nullptr) {
      free(expr->expr.Dict.keys);
      expr->expr.Dict.keys = nullptr;
    }
    if (expr->expr.Dict.values != nullptr) {
      free(expr->expr.Dict.values);
      expr->expr.Dict.values = nullptr;
    }
    expr->expr.Dict.len = 0;
  }
  if (expr->type == ExprType_Set && expr->expr.Set.len != 0 && expr->expr.Set.values != nullptr) {
    free(expr->expr.Set.values);
    expr->expr.Set.values = nullptr;
    expr->expr.Set.len = 0;
  }
  if (expr->type == ExprType_TypeAnnotated && expr->expr.TypeAnnotated.paramsLen != 0 &&
      expr->expr.TypeAnnotated.params != nullptr) {
    free(expr->expr.TypeAnnotated.params);
    expr->expr.TypeAnnotated.params = nullptr;
    expr->expr.TypeAnnotated.paramsLen = 0;
  }
}

void ClearExprPool() { gExprPool.FreeAll(); }

ExprsConstPtr ExprList() { return &gExprPool.nodes; }

// Stmt pool: per-thread for the same reason as the expr pool above, with the
// same ownership shape (the pool object releases the nodes in its destructor
// before the vector frees its buffer).
void ClearStmtGraphArgsMemory(StmtPtr stmt);
void ClearStmtGraphBodyMemory(StmtPtr stmt);
void ClearStmtFunctionArgsMemory(StmtPtr stmt);
void ClearStmtFunctionBodyMemory(StmtPtr stmt);
void ClearStmtClassBodyMemory(StmtPtr stmt);
void ClearStmtPropertyBodyMemory(StmtPtr stmt);
void ClearStmtBlockBodyMemory(StmtPtr stmt);
void ClearStmtIfMemory(StmtPtr stmt);
void ClearStmtForMemory(StmtPtr stmt);
void ClearStmtWhileMemory(StmtPtr stmt);
void ClearStmtTryMemory(StmtPtr stmt);
void ClearStmtMultiAssignMemory(StmtPtr stmt);
void ClearStmtExternMemory(StmtPtr stmt);
void ClearStmtModuleMemory(StmtPtr stmt);

namespace {
struct StmtNodePool {
  std::vector<StmtPtr> nodes;
  ~StmtNodePool() { FreeAll(); }
  void FreeAll() {
    for (StmtPtr stmt : nodes) {
      ClearStmtGraphArgsMemory(stmt);
      ClearStmtGraphBodyMemory(stmt);
      ClearStmtFunctionArgsMemory(stmt);
      ClearStmtFunctionBodyMemory(stmt);
      ClearStmtClassBodyMemory(stmt);
      ClearStmtPropertyBodyMemory(stmt);
      ClearStmtBlockBodyMemory(stmt);
      ClearStmtIfMemory(stmt);
      ClearStmtForMemory(stmt);
      ClearStmtWhileMemory(stmt);
      ClearStmtTryMemory(stmt);
      ClearStmtMultiAssignMemory(stmt);
      ClearStmtExternMemory(stmt);
      ClearStmtModuleMemory(stmt);
      free(stmt);
    }
    nodes.clear();
  }
};
}  // namespace

static thread_local StmtNodePool gStmtPool;

StmtPtr NewStmt() {
  // calloc for the same reason as NewExpr: reused pool memory must start
  // zeroed or stale bytes surface as bogus AST flags.
  (void)gStmtPool.nodes.emplace_back((StmtPtr)calloc(1, sizeof(Stmt)));
  return gStmtPool.nodes.back();
}

void ClearStmtGraphArgsMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Graph && stmt->stmt.Graph.argsLen != 0 && stmt->stmt.Graph.args != nullptr) {
    free(stmt->stmt.Graph.args);
    stmt->stmt.Graph.args = nullptr;
    stmt->stmt.Graph.argsLen = 0;
  }
}

void ClearStmtGraphBodyMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Graph && stmt->stmt.Graph.len != 0 && stmt->stmt.Graph.body != nullptr) {
    free(stmt->stmt.Graph.body);
    stmt->stmt.Graph.body = nullptr;
    stmt->stmt.Graph.len = 0;
  }
}

void ClearStmtFunctionArgsMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Function && stmt->stmt.Function.argsLen != 0 && stmt->stmt.Function.args != nullptr) {
    free(stmt->stmt.Function.args);
    stmt->stmt.Function.args = nullptr;
    stmt->stmt.Function.argsLen = 0;
  }
}

void ClearStmtFunctionBodyMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Function && stmt->stmt.Function.len != 0 && stmt->stmt.Function.body != nullptr) {
    free(stmt->stmt.Function.body);
    stmt->stmt.Function.body = nullptr;
    stmt->stmt.Function.len = 0;
  }
}

void ClearStmtClassBodyMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Class && stmt->stmt.Class.len != 0 && stmt->stmt.Class.body != nullptr) {
    free(stmt->stmt.Class.body);
    stmt->stmt.Class.body = nullptr;
    stmt->stmt.Class.len = 0;
  }
}

void ClearStmtPropertyBodyMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Property) {
    if (stmt->stmt.Property.getLen != 0 && stmt->stmt.Property.getBody != nullptr) {
      free(stmt->stmt.Property.getBody);
      stmt->stmt.Property.getBody = nullptr;
      stmt->stmt.Property.getLen = 0;
    }
    if (stmt->stmt.Property.setLen != 0 && stmt->stmt.Property.setBody != nullptr) {
      free(stmt->stmt.Property.setBody);
      stmt->stmt.Property.setBody = nullptr;
      stmt->stmt.Property.setLen = 0;
    }
  }
}

void ClearStmtBlockBodyMemory(StmtPtr stmt) {
  if (stmt->type == StmtType_Block && stmt->stmt.Block.len != 0 && stmt->stmt.Block.body != nullptr) {
    free(stmt->stmt.Block.body);
    stmt->stmt.Block.body = nullptr;
    stmt->stmt.Block.len = 0;
  }
}

void ClearStmtIfMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_If) {
    return;
  }
  if (stmt->stmt.If.ifLen != 0 && stmt->stmt.If.ifBody != nullptr) {
    free(stmt->stmt.If.ifBody);
    stmt->stmt.If.ifBody = nullptr;
    stmt->stmt.If.ifLen = 0;
  }
  if (stmt->stmt.If.elseLen != 0 && stmt->stmt.If.elseBody != nullptr) {
    free(stmt->stmt.If.elseBody);
    stmt->stmt.If.elseBody = nullptr;
    stmt->stmt.If.elseLen = 0;
  }
}

void ClearStmtForMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_For) {
    return;
  }
  if (stmt->stmt.For.len != 0 && stmt->stmt.For.body != nullptr) {
    free(stmt->stmt.For.body);
    stmt->stmt.For.body = nullptr;
    stmt->stmt.For.len = 0;
  }
}

void ClearStmtWhileMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_While) {
    return;
  }
  if (stmt->stmt.While.len != 0 && stmt->stmt.While.body != nullptr) {
    free(stmt->stmt.While.body);
    stmt->stmt.While.body = nullptr;
    stmt->stmt.While.len = 0;
  }
}

void ClearStmtModuleMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_Module) {
    return;
  }
  if (stmt->stmt.Module.len != 0 && stmt->stmt.Module.body != nullptr) {
    free(stmt->stmt.Module.body);
    stmt->stmt.Module.body = nullptr;
    stmt->stmt.Module.len = 0;
  }
}

void ClearStmtTryMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_Try) {
    return;
  }
  if (stmt->stmt.Try.tryLen != 0 && stmt->stmt.Try.tryBody != nullptr) {
    free(stmt->stmt.Try.tryBody);
    stmt->stmt.Try.tryBody = nullptr;
    stmt->stmt.Try.tryLen = 0;
  }
  if (stmt->stmt.Try.catchCount > 0 && stmt->stmt.Try.catchBodies != nullptr) {
    for (size_t i = 0; i < stmt->stmt.Try.catchCount; ++i) {
      if (stmt->stmt.Try.catchBodies[i] != nullptr) {
        free(stmt->stmt.Try.catchBodies[i]);
      }
    }
    free(stmt->stmt.Try.catchTypeNames);
    free(stmt->stmt.Try.catchVars);
    free(stmt->stmt.Try.catchBodyLens);
    free(stmt->stmt.Try.catchBodies);
    stmt->stmt.Try.catchTypeNames = nullptr;
    stmt->stmt.Try.catchVars = nullptr;
    stmt->stmt.Try.catchBodyLens = nullptr;
    stmt->stmt.Try.catchBodies = nullptr;
    stmt->stmt.Try.catchCount = 0;
  }
  if (stmt->stmt.Try.finallyLen != 0 && stmt->stmt.Try.finallyBody != nullptr) {
    free(stmt->stmt.Try.finallyBody);
    stmt->stmt.Try.finallyBody = nullptr;
    stmt->stmt.Try.finallyLen = 0;
  }
}

void ClearStmtMultiAssignMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_MultiAssign) {
    return;
  }
  if (stmt->stmt.MultiAssign.targets != nullptr) {
    free(stmt->stmt.MultiAssign.targets);
    stmt->stmt.MultiAssign.targets = nullptr;
  }
  if (stmt->stmt.MultiAssign.typeAnnotations != nullptr) {
    free(stmt->stmt.MultiAssign.typeAnnotations);
    stmt->stmt.MultiAssign.typeAnnotations = nullptr;
  }
  stmt->stmt.MultiAssign.targetsLen = 0;
}

void ClearStmtExternMemory(StmtPtr stmt) {
  if (stmt->type != StmtType_Extern) {
    return;
  }
  if (stmt->stmt.Extern.len != 0 && stmt->stmt.Extern.names != nullptr) {
    free(stmt->stmt.Extern.names);
    stmt->stmt.Extern.names = nullptr;
    stmt->stmt.Extern.len = 0;
  }
}

void ClearStmtPool() { gStmtPool.FreeAll(); }

StmtsConstPtr StmtList() { return &gStmtPool.nodes; }

const std::string ToString(StmtConstPtr stmt) {
  switch (stmt->type) {
    case StmtType_Return: {
      return "Return";
    }
    case StmtType_Assign: {
      return "Assign";
    }
    case StmtType_MultiAssign: {
      return "MultiAssign{len:" + std::to_string(stmt->stmt.MultiAssign.targetsLen) + "}";
    }
    case StmtType_AugAssign: {
      return "AugAssign{" + std::string(ToStr(stmt->stmt.AugAssign.op)) + '}';
    }
    case StmtType_Graph: {
      return "Graph";
    }
    case StmtType_Function: {
      return "Function";
    }
    case StmtType_Class: {
      return "Class";
    }
    case StmtType_Property: {
      std::string result = "Property{";
      if (stmt->stmt.Property.name != nullptr) {
        result += *stmt->stmt.Property.name->expr.Name.identifier;
      }
      if (stmt->stmt.Property.getLen > 0) {
        result += ", get";
      }
      if (stmt->stmt.Property.setLen > 0) {
        result += ", set";
      }
      return result + "}";
    }
    case StmtType_Block: {
      return "Block";
    }
    case StmtType_StdCin: {
      return "StdCin";
    }
    case StmtType_StdCout: {
      return "StdCout";
    }
    case StmtType_Try: {
      return "Try";
    }
    case StmtType_Throw: {
      return "Throw";
    }
    case StmtType_Import: {
      std::string result = "Import{module=";
      if (stmt->stmt.Import.moduleName != nullptr) {
        result += *stmt->stmt.Import.moduleName->expr.Name.identifier;
      }
      if (stmt->stmt.Import.symbolName != nullptr) {
        result += ", symbol=" + *stmt->stmt.Import.symbolName->expr.Name.identifier;
      }
      if (stmt->stmt.Import.alias != nullptr) {
        result += ", alias=" + *stmt->stmt.Import.alias->expr.Name.identifier;
      }
      return result + "}";
    }
    case StmtType_Break: {
      return "Break";
    }
    case StmtType_Continue: {
      return "Continue";
    }
    case StmtType_Pass: {
      return "Pass";
    }
    case StmtType_If: {
      return "If";
    }
    case StmtType_For: {
      return "For";
    }
    case StmtType_While: {
      return "While";
    }
    case StmtType_Expr: {
      return "Expr";
    }
    case StmtType_TypeDecl: {
      std::string result = "TypeDecl{name=";
      if (stmt->stmt.TypeDecl.name != nullptr) {
        result += *stmt->stmt.TypeDecl.name->expr.Name.identifier;
      }
      result += ", type=";
      if (stmt->stmt.TypeDecl.typeName != nullptr) {
        result += ToString(stmt->stmt.TypeDecl.typeName);
      }
      return result + "}";
    }
    case StmtType_Yield: {
      if (stmt->stmt.Yield.value != nullptr) {
        return "Yield(" + ToString(stmt->stmt.Yield.value) + ")";
      }
      return "Yield";
    }
    case StmtType_Extern: {
      return "Extern";
    }
    case StmtType_Module: {
      return "Module";
    }
    default:
      return "...";
  }
}

const std::string ToString(ExprConstPtr expr) {
  if (expr == nullptr) {
    return "Expr{null}";
  }

  switch (expr->type) {
    case ExprType_Binary: {
      return std::string(ToStr(expr->expr.Binary.op));
    }
    case ExprType_Ternary: {
      return "Ternary";
    }
    case ExprType_Unary: {
      return std::string(ToStr(expr->expr.Unary.op));
    }
    case ExprType_Name: {
      return "Name{" + *expr->expr.Name.identifier + "}";
    }
    case ExprType_Literal: {
      return "Literal{" + std::string(ToStr(expr->expr.Literal.kind)) + ':' +
             ConvertEscapeString(*expr->expr.Literal.value) + '}';
    }
    case ExprType_List: {
      return "List{len:" + std::to_string(expr->expr.List.len) + "}";
    }
    case ExprType_Dict: {
      return "Dict{len:" + std::to_string(expr->expr.Dict.len) + "}";
    }
    case ExprType_Set: {
      return "Set{len:" + std::to_string(expr->expr.Set.len) + "}";
    }
    case ExprType_Call: {
      return "Call";
    }
    case ExprType_KwPair: {
      return "KwPair";
    }
    case ExprType_Attribute: {
      return "Attribute";
    }
    case ExprType_Subscript: {
      return "Subscript";
    }
    case ExprType_Slice: {
      return "Slice";
    }
    case ExprType_TypeAnnotated: {
      std::string result = "TypeAnnotated{base=";
      if (expr->expr.TypeAnnotated.baseType != nullptr) {
        result += ToString(expr->expr.TypeAnnotated.baseType);
      }
      result += ", params=[" + std::to_string(expr->expr.TypeAnnotated.paramsLen) + "]}";
      return result;
    }
    case ExprType_Wildcard: {
      return "Wildcard";
    }
    case ExprType_Co: {
      return "Co";
    }
    case ExprType_AnonFunc: {
      return "AnonFunc";
    }
    default:
      return "?";
  }
}
}  // namespace parser
}  // namespace lang
