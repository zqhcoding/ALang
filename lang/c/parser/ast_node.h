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

#ifndef __PARSER_AST_NODE_H__
#define __PARSER_AST_NODE_H__

#include <vector>

#include "lexer/token.h"

namespace lang {
namespace parser {
using namespace lexer;

typedef struct ExprNode *ExprPtr;
typedef const struct ExprNode *ExprConstPtr;

typedef std::vector<ExprPtr> Exprs;
typedef std::vector<ExprPtr> *ExprsPtr;
typedef const std::vector<ExprPtr> *ExprsConstPtr;

typedef struct StmtNode *StmtPtr;
typedef const struct StmtNode *StmtConstPtr;

typedef std::vector<StmtPtr> Stmts;
typedef std::vector<StmtPtr> *StmtsPtr;
typedef const std::vector<StmtPtr> *StmtsConstPtr;

// Expr pool.
ExprPtr NewExpr();
void ClearExprPool();
ExprsConstPtr ExprList();
void ClearExprListMemory(ExprPtr expr);

// Stmt pool.
StmtPtr NewStmt();
void ClearStmtPool();
StmtsConstPtr StmtList();

// Statement type.
#define STMT(type) StmtType_##type,
enum StmtType {
#include "stmt.list"
  StmtType_End,
};
#undef STMT

// Statement node type.
typedef struct StmtNode {
  StmtType type = StmtType_End;
  union {
    struct {
      size_t len{0};
      StmtConstPtr *body{nullptr};
    } Module;
    struct {
      ExprConstPtr value{nullptr};
    } Expr;
    struct {
      ExprConstPtr name{nullptr};
      ExprConstPtr typeName{nullptr};
      bool isConst{false};  // `const x : T` -- read-only binding
    } TypeDecl;
    struct {
      ExprConstPtr target{nullptr};
      ExprConstPtr value{nullptr};
      ExprConstPtr typeName{nullptr};
      bool isConst{false};  // `const x = value` -- read-only binding
    } Assign;
    struct {
      ExprConstPtr *targets{nullptr};
      size_t targetsLen{0};
      ExprConstPtr *typeAnnotations{nullptr};  // per-target type annotations (nullptr = no annotation)
      ExprConstPtr value{nullptr};
      bool isConst{false};  // `const a, b = value` -- read-only bindings
    } MultiAssign;
    struct {
      ExprConstPtr target{nullptr};
      OpId op;
      ExprConstPtr value{nullptr};
    } AugAssign;
    struct {
      ExprConstPtr value{nullptr};
    } Return;
    struct {
      ExprConstPtr name{nullptr};
      size_t argsLen{0};
      StmtConstPtr *args{nullptr};
      size_t len{0};
      StmtConstPtr *body{nullptr};
    } Graph;
    struct {
      ExprConstPtr name{nullptr};
      size_t argsLen{0};
      StmtConstPtr *args{nullptr};
      size_t len{0};
      StmtConstPtr *body{nullptr};
      ExprConstPtr returnType{nullptr};  // Return type annotation (e.g., : int)
      bool isAnonymous{false};           // true for `function(x) {...}` expression literals
    } Function;
    struct {
      ExprConstPtr name{nullptr};
      ExprConstPtr bases{nullptr};
      size_t len{0};
      StmtConstPtr *body{nullptr};
    } Class;
    struct {
      ExprConstPtr name{nullptr};         // property name identifier
      ExprConstPtr initializer{nullptr};  // optional backing-slot default value (nullptr = none)
      size_t getLen{0};
      StmtConstPtr *getBody{nullptr};  // getter body statements (empty when absent)
      size_t setLen{0};
      StmtConstPtr *setBody{nullptr};     // setter body statements (empty when absent)
      ExprConstPtr setterParam{nullptr};  // setter value parameter name (nullptr when no setter)
    } Property;
    struct {
      size_t len{0};
      StmtConstPtr *body{nullptr};
    } Block;
    struct {
      ExprConstPtr value{nullptr};
    } StdCin;
    struct {
      ExprConstPtr value{nullptr};
    } StdCout;
    struct {
      ExprConstPtr condition{nullptr};
      size_t ifLen{0};
      StmtConstPtr *ifBody{nullptr};
      size_t elseLen{0};
      StmtConstPtr *elseBody{nullptr};
    } If;
    struct {
      ExprConstPtr element{nullptr};
      ExprConstPtr iterator{nullptr};
      size_t len{0};
      StmtConstPtr *body{nullptr};
    } For;
    struct {
      ExprConstPtr condition{nullptr};
      size_t len{0};
      StmtConstPtr *body{nullptr};
    } While;
    struct {
      ExprConstPtr moduleName{nullptr};  // Module name (e.g., "Aaa")
      ExprConstPtr symbolName{nullptr};  // Optional symbol name (e.g., "PI" for import Aaa.PI)
      ExprConstPtr alias{nullptr};  // Optional alias (e.g., "A" for import Aaa as A, or "PI" for import Aaa.PI as PI)
      ExprConstPtr initializerList{
        nullptr};  // Optional initializer list (e.g., (name="production") for import config(name="production"))
    } Import;
    struct {
      size_t tryLen{0};
      StmtConstPtr *tryBody{nullptr};
      size_t catchCount{0};
      ExprConstPtr *catchTypeNames{nullptr};  // type filter per catch (nullptr = catch all)
      ExprConstPtr *catchVars{nullptr};       // catch variable per catch (nullptr = bare)
      size_t *catchBodyLens{nullptr};         // body length per catch
      StmtConstPtr **catchBodies{nullptr};    // body statement arrays per catch
      size_t finallyLen{0};
      StmtConstPtr *finallyBody{nullptr};
    } Try;
    struct {
      ExprConstPtr value{nullptr};  // nullptr for bare throw (re-throw)
    } Throw;
    struct {
      ExprConstPtr value{nullptr};  // nullptr = bare yield (cooperative coroutine yield)
    } Yield;
    struct {
      size_t len{0};
      ExprConstPtr *names{nullptr};
    } Extern;
  } stmt;
  int lineStart{-1};
  int lineEnd{-1};
  int columnStart{-1};
  int columnEnd{-1};
} Stmt;

#define EXPR(type) ExprType_##type,
enum ExprType {
#include "expr.list"
  ExprType_End,
};
#undef EXPR

typedef struct ExprNode {
  ExprType type = ExprType_End;
  union {
    struct {
      StmtConstPtr func{nullptr};  // The underlying anonymous Function statement (name == nullptr)
    } AnonFunc;
    struct {
      OpId op;
      ExprConstPtr left{nullptr};
      ExprConstPtr right{nullptr};
    } Binary;
    struct {
      ExprConstPtr condition{nullptr};
      ExprConstPtr trueExpr{nullptr};
      ExprConstPtr falseExpr{nullptr};
    } Ternary;
    struct {
      OpId op;
      ExprConstPtr operand{nullptr};
    } Unary;
    struct {
      const std::string *identifier{nullptr};
    } Name;
    struct {
      LtId kind;
      const std::string *value{nullptr};
    } Literal;
    struct {
      size_t len{0};
      ExprConstPtr *values{nullptr};
    } List;
    struct {
      size_t len{0};
      ExprConstPtr *keys{nullptr};
      ExprConstPtr *values{nullptr};
    } Dict;
    struct {
      size_t len{0};
      ExprConstPtr *values{nullptr};
    } Set;
    struct {
      ExprConstPtr function{nullptr};
      ExprConstPtr list{nullptr};
    } Call;
    struct {
      ExprConstPtr name{nullptr};   // keyword name (ExprType_Name node)
      ExprConstPtr value{nullptr};  // keyword value expression
    } KwPair;
    struct {
      ExprConstPtr entity{nullptr};
      ExprConstPtr attribute{nullptr};
    } Attribute;
    struct {
      ExprConstPtr entity{nullptr};
      ExprConstPtr index{nullptr};
    } Subscript;
    struct {
      ExprConstPtr entity{nullptr};
      ExprConstPtr start{nullptr};  // nullptr means omitted (default: 0 or len-1)
      ExprConstPtr end{nullptr};    // nullptr means omitted (default: len or -1)
      ExprConstPtr step{nullptr};   // nullptr means omitted (default: 1)
    } Slice;
    struct {
      ExprConstPtr baseType{nullptr};
      size_t paramsLen{0};
      ExprConstPtr *params{nullptr};
    } TypeAnnotated;
    struct {
      bool wildcard{true};
    } Wildcard;
    struct {
      ExprConstPtr call{nullptr};
    } Co;
  } expr;
  int lineStart;
  int lineEnd;
  int columnStart;
  int columnEnd;
} Expr;

const std::string ToString(StmtConstPtr stmt);
const std::string ToString(ExprConstPtr expr);
}  // namespace parser
}  // namespace lang

#endif  // __PARSER_AST_NODE_H__