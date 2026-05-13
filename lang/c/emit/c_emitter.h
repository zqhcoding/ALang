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

#ifndef __EMIT_C_EMITTER_H__
#define __EMIT_C_EMITTER_H__

#include <map>
#include <set>
#include <sstream>
#include <string>

#include "parser/parser.h"

namespace lang {
namespace emit {

class CEmitter {
 public:
  explicit CEmitter(parser::Parser *parser);
  ~CEmitter() = default;

  void Emit();
  void WriteToFile(const std::string &filename);
  const std::string &GetCCode() const { return cCode_; }

 private:
  // Statement emission
  void EmitModule(parser::StmtConstPtr stmt);
  void EmitFunction(parser::StmtConstPtr stmt);
  void EmitClass(parser::StmtConstPtr stmt);
  void EmitIf(parser::StmtConstPtr stmt);
  void EmitWhile(parser::StmtConstPtr stmt);
  void EmitFor(parser::StmtConstPtr stmt);
  void EmitAssign(parser::StmtConstPtr stmt);
  void EmitAugAssign(parser::StmtConstPtr stmt);
  void EmitReturn(parser::StmtConstPtr stmt);
  void EmitBlock(parser::StmtConstPtr stmt);
  void EmitStdCout(parser::StmtConstPtr stmt);
  void EmitStdCin(parser::StmtConstPtr stmt);
  void EmitBreak(parser::StmtConstPtr stmt);
  void EmitContinue(parser::StmtConstPtr stmt);
  void EmitPass(parser::StmtConstPtr stmt);
  void EmitImport(parser::StmtConstPtr stmt);
  void EmitExprStmt(parser::StmtConstPtr stmt);
  void EmitStmt(parser::StmtConstPtr stmt);

  // Expression emission - returns C code string
  std::string EmitExpr(parser::ExprConstPtr expr);
  std::string EmitBinary(parser::ExprConstPtr expr);
  std::string EmitUnary(parser::ExprConstPtr expr);
  std::string EmitCall(parser::ExprConstPtr expr);
  std::string EmitName(parser::ExprConstPtr expr);
  std::string EmitLiteral(parser::ExprConstPtr expr);
  std::string EmitList(parser::ExprConstPtr expr);
  std::string EmitAttribute(parser::ExprConstPtr expr);

  // Type inference
  std::string InferType(parser::ExprConstPtr expr);
  std::string InferReturnType(parser::StmtConstPtr funcStmt);
  std::string FindReturnTypeWithContext(parser::StmtConstPtr stmt, const std::string &funcName);
  std::string InferTypeWithContext(parser::ExprConstPtr expr, const std::string &funcName);
  void TrackSymbolType(const std::string &name, parser::ExprConstPtr value);
  std::string GetSymbolType(const std::string &name);

  // Helpers
  std::string MangleName(const std::string &name);
  void EmitIndent();
  void EmitHeader();
  void EmitForwardDeclarations();
  std::string InferParamTypeFromUsage(parser::StmtConstPtr funcStmt, const std::string &paramName);
  std::string InferParamTypeFromStmt(parser::StmtConstPtr stmt, const std::string &paramName);
  std::string InferParamTypeFromExpr(parser::ExprConstPtr expr, const std::string &paramName);
  void PreScanFunctionCalls(parser::StmtConstPtr moduleStmt);
  void ScanFunctionCallsInStmt(parser::StmtConstPtr stmt);
  void ScanFunctionCallsInExpr(parser::ExprConstPtr expr);
  void EmitMainWrapper();

  // Class/struct support
  void EmitStructDef(parser::StmtConstPtr stmt);
  void EmitClassForwardDecls(parser::StmtConstPtr stmt);
  void EmitClassMethods(parser::StmtConstPtr stmt);
  void EmitClassConstructor(const std::string &className, const std::string &structName,
                             parser::StmtConstPtr funcStmt, const std::map<std::string, std::string> &attributes);
  void EmitClassMethod(const std::string &className, const std::string &structName,
                        parser::StmtConstPtr funcStmt);
  void EmitMethodStmt(parser::StmtConstPtr stmt, const std::string &structName);
  std::string EmitMethodExpr(parser::ExprConstPtr expr, const std::string &structName);

  // Pre-scan for variable usage
  void PreScanModule(parser::StmtConstPtr stmt);
  void PreScanStmt(parser::StmtConstPtr stmt);
  void PreScanExpr(parser::ExprConstPtr expr);
  void CollectVariableUsage(const std::string &name);

  parser::Parser *parser_;
  parser::StmtConstPtr module_;
  std::stringstream output_;
  std::string cCode_;
  int indent_{0};

  // Symbol tracking
  std::map<std::string, std::string> symbolTypes_;  // name -> C type
  std::set<std::string> globalSymbols_;
  std::set<std::string> localSymbols_;
  std::set<std::string> declaredFunctions_;
  std::vector<std::string> functionForwardDecls_;

  // Current context
  bool inFunction_{false};
  std::string currentFunctionName_;
};

}  // namespace emit
}  // namespace lang

#endif  // __EMIT_C_EMITTER_H__