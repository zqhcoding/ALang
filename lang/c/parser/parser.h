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

#ifndef __PARSER_PARSER_H__
#define __PARSER_PARSER_H__

#include <string>

#include "lexer/lexer.h"
#include "parser/ast_node.h"

namespace lang {
namespace parser {
using namespace lexer;

// Default cap on parser recursion depth (expression AND statement nesting).
// The recursive-descent parser is the widest C++-stack consumer per AST level
// (~13 frames/level through the precedence chain); downstream AST walkers
// (compiler, visitors) use fewer frames and are transitively bounded by this.
// Overridable via the AL_PARSE_DEPTH environment variable.
constexpr int kDefaultMaxNestingDepth = 1000;

class Parser {
 public:
  explicit Parser(const std::string &filename, bool skipPoolClear = false);
  explicit Parser(Lexer *lexer, bool skipPoolClear = false);
  ~Parser();

  // Parse statements.
  StmtPtr ParseCode();

  const std::string &filename() const { return lexer_->filename(); }

  void DumpAst();

  // Skip pool clearing in destructor (used for imported modules)
  void SetSkipPoolClear(bool skip) { skipPoolClear_ = skip; }

  // Statement-level error recovery (language server / --check): a fatal
  // parse error inside a statement records its diagnostic and resyncs at
  // the next statement boundary instead of aborting the parse, so one
  // broken statement does not hide the rest of the file. The CLI leaves
  // this off (first fatal still aborts, byte-identical to the historical
  // behaviour).
  void SetErrorRecovery(bool recovery) { errorRecovery_ = recovery; }
  bool errorRecovery() const { return errorRecovery_; }

 private:
  bool errorRecovery_{false};
  // Parse expression.
  ExprPtr ParseExpr();
  ExprPtr ParseTernary();
  ExprPtr ParseLogicalOr();
  ExprPtr ParseLogicalAnd();
  ExprPtr ParseLogical();
  ExprPtr ParseBitwiseOr();
  ExprPtr ParseBitwiseXor();
  ExprPtr ParseBitwiseAnd();
  ExprPtr ParseShift();
  ExprPtr ParseComparison();
  ExprPtr ParseAdditive();
  ExprPtr ParseMultiplicative();
  ExprPtr ParseUnary();
  ExprPtr ParseCallAndAttribute();
  ExprPtr ParseSubscript(ExprPtr entity);
  ExprPtr ParseAttribute(ExprPtr entity);
  ExprPtr ParseCall(ExprPtr func);
  ExprPtr ParseCallArgs();
  // Reject postfix type annotation in call arguments (e.g. foo(5 : int)).
  // ALang does not support this syntax; users should use explicit type
  // conversion builtins instead (int(x), float(x), str(x)).
  void RejectCallArgAnnotation();
  // Hard syntax error for a consumed operator whose right operand failed to
  // parse. The caller cannot backtrack (the operator token is gone), so this
  // must not degrade into a silently dropped statement.
  [[noreturn]] void RejectDanglingOperator(TokenConstPtr op);
  ExprPtr ParseGroupedExpr();  // Parse (expr) grouping
  ExprPtr ParseList(bool allowGrouping = false);
  ExprPtr ParseDict();
  // Splits a glued-suffix numeric literal in dict-key position back into the
  // key/value pair ("{1:int}" - see the definition for the shape rules).
  bool TryParseGluedDictPair(ExprPtr &keyOut, ExprPtr &valueOut);
  ExprPtr ParsePrimary();
  ExprPtr ParseIdentifier();
  ExprPtr ParseCo();
  ExprPtr ParseLiteral();
  ExprPtr ParseTypeExpr();

  // Parse statement.
  StmtPtr ParseStmtExpr();
  StmtPtr ParseTypeDecl();
  StmtPtr ParseAssign();
  StmtPtr ParseAugAssign();
  void RejectEmptyAssignRhs();
  void RejectUnterminatedSubscript();
  StmtPtr ParseReturn();
  ExprPtr ParseTypeAnnotation();
  StmtPtr ParseArgument();
  Stmts ParseGraphArgs();
  StmtPtr ParseGraphDef();
  Stmts ParseFunctionArgs();
  StmtPtr ParseFunctionDef();
  ExprPtr ParseFunctionLiteralExpr();
  StmtPtr ParseFunctionTail(ExprConstPtr id, size_t kwLineno, int kwColStart, int kwColEnd);
  StmtPtr ParseClassDef();
  StmtPtr ParseProperty();
  StmtPtr ParseStdCinCout();
  StmtPtr ParseIf(bool allowElif = false);
  StmtPtr ParseFor();
  StmtPtr ParseWhile();
  StmtPtr ParseBreak();
  StmtPtr ParseContinue();
  StmtPtr ParsePass();
  StmtPtr ParseImport();
  StmtPtr ParseTry();
  StmtPtr ParseThrow();
  StmtPtr ParseYield();
  StmtPtr ParseExtern();
  StmtPtr ParseBlock();
  StmtPtr ParserCode();
  // Statement dispatch body, run after the const/static/inline modifier
  // prefix is consumed by ParserCode.
  StmtPtr ParserCodeInner();
  StmtPtr ParseModule();

  TokenConstPtr PreviousToken();
  TokenConstPtr NextToken();
  TokenConstPtr CurrentToken();
  TokenConstPtr GetToken();
  void RemoveToken();
  void SkipCommentTokens();

  size_t TokenPos();
  void SetTokenPos(size_t pos);

  bool Finish();

  bool ParseStmts(StmtsPtr stmts);

  const std::string LineString(TokenConstPtr token);
  const std::string LineString();
  const std::string LineString(ExprConstPtr expr);
  const std::string LineString(StmtConstPtr stmt);

  void ReportError(const std::string &msg);
  void ReportError(TokenConstPtr token, const std::string &msg);
  void ReportError(ExprConstPtr expr, const std::string &msg);
  void ReportError(StmtConstPtr stmt, const std::string &msg);

  // Fatal parse error: records into the active diagnostic sink (language
  // server) or prints byte-identically to the historical ReportError, then
  // throws FrontendFatal. The CLI top level catches it and exits with
  // EXIT_FAILURE; embedding contexts (eval/exec) catch it as a
  // std::runtime_error and convert to a catchable RuntimeError.
  [[noreturn]] void FatalError(const std::string &msg);
  [[noreturn]] void FatalError(TokenConstPtr token, const std::string &msg);
  [[noreturn]] void FatalError(ExprConstPtr expr, const std::string &msg);
  [[noreturn]] void FatalError(StmtConstPtr stmt, const std::string &msg);

  // Recovery: skip tokens up to (not past) the next statement boundary.
  // Returns false when the token stream cannot make progress (Finish or
  // the same position as the previous resync), which rethrows the fatal.
  bool RecoverToStatementBoundary(TokenConstPtr errorSite);
  TokenConstPtr lastRecoveryStop_{nullptr};

  // Class-body nesting depth while parsing. `weak` is a contextual attribute
  // modifier whose interception only fires inside a class body (the token
  // lexes as an ordinary identifier everywhere else).
  int classBodyDepth_{0};

  Lexer *lexer_;
  bool selfManagedLexer_{false};
  bool skipPoolClear_{false};  // Skip pool clearing for imported modules

  // RAII recursion-depth guard for the parser's recursive descent. Exceeding
  // the limit is a clean compile error ("... nesting too deep (limit N)")
  // instead of a SIGSEGV. exprDepth_ covers the expression
  // chokepoints (ParseExpr / ParseUnary / ParseTypeExpr), stmtDepth_ covers
  // the statement chokepoint (ParseStmts).
  class DepthGuard {
   public:
    DepthGuard(Parser *parser, int &counter) : parser_{parser}, counter_{counter} {
      ++counter_;
      if (counter_ > parser_->maxNestingDepth_) {
        parser_->ReportNestingTooDeep();
      }
    }
    ~DepthGuard() { --counter_; }

    DepthGuard(const DepthGuard &) = delete;
    DepthGuard &operator=(const DepthGuard &) = delete;

   private:
    Parser *parser_;
    int &counter_;
  };

  void ReportNestingTooDeep();

  StmtPtr module_{nullptr};
  size_t tokenPos_{0};
  int exprDepth_{0};
  int stmtDepth_{0};
  int maxNestingDepth_{kDefaultMaxNestingDepth};
};
}  // namespace parser
}  // namespace lang

#endif  // __PARSER_PARSER_H__
