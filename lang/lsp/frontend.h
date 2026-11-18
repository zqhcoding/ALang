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

// Reusable frontend facade for tooling: parse a file
// or text into AST + tokens + diagnostics without initializing a VM and
// without writing .alc caches. The interpreter CLI keeps its own pipeline;
// this facade is what the language server, --check and --gen-stubs build on.
//
// LIFETIME CONTRACT: AST nodes and token strings come from process-global
// pools owned collectively by live Parser/Lexer objects (see ast_node.cc).
// At most ONE ParseOutcome may be alive at a time: destroy the previous
// outcome (or call its Close()) before starting the next parse. The
// language-server document store serializes parses accordingly.

#ifndef __FRONTEND_FRONTEND_H__
#define __FRONTEND_FRONTEND_H__

#include <memory>
#include <string>
#include <vector>

#include "common/diagnostic.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

namespace lang {
namespace frontend {

// One recorded initializer type from the analysis pass: the target name's
// position (1-based line, 0-based byte cols, exclusive end) and the
// rendered type ("int", "list[int]", ...).
struct AnalysisType {
  int line = 0;
  int colStart = 0;
  int colEnd = 0;
  std::string type;
};

struct ParseOutcome {
  // Collected diagnostics (errors + warnings). Multiple errors appear when
  // recovery is enabled; a single one otherwise (first fatal).
  DiagnosticSink sink;

  // AST root (StmtType_Module) or nullptr when the input is unparseable.
  // Valid only while this outcome is alive (see the header comment).
  parser::StmtPtr module = nullptr;

  // Token stream of the parse (owned by the lexer below); null when a
  // lexer-level fatal aborted the scan.
  const std::vector<lexer::Token> *tokens = nullptr;

  // The text that was parsed (read from disk or provided by the caller).
  std::string source;

  // Initializer types recorded by the analysis pass (ParseOptions.analysis;
  // empty otherwise). Flat copies -- they outlive the analysis Compiler.
  std::vector<AnalysisType> analysisTypes;

  // Semantic token records from the analysis pass (ParseOptions.analysis;
  // empty otherwise): 1-based line, 0-based byte cols, exclusive end; kind
  // mirrors compiler::Compiler::SemanticTokenKind (0 = type, 1 = function).
  struct TokenRecord {
    int line = 0;
    int colStart = 0;
    int colEnd = 0;
    int kind = 0;
  };
  std::vector<TokenRecord> tokenRecords;

  // Keeps the AST and token strings alive. Destroy via Close() or
  // destruction, strictly before the next ParseText/ParseFile.
  std::unique_ptr<lexer::Lexer> lexer;
  std::unique_ptr<parser::Parser> parser;

  // Source name used in diagnostics (path or a caller-provided label).
  const std::string &name() const { return lexer->filename(); }

  bool HasErrors() const { return sink.HasErrors(); }

  // Release the parse (clears the shared pools through ~Parser). Safe to
  // call on an already-closed outcome.
  void Close();
};

struct ParseOptions {
  // Statement-level error recovery: collect multiple diagnostics instead of
  // stopping at the first fatal. Default on --
  // the CLI keeps its own non-recovering pipeline and is unaffected.
  bool recovery = true;
  // Run a compiler pass over a clean parse to surface semantic diagnostics
  // (type mismatches, arity errors, ...). Skipped when the parse has errors
  // or when the AST is null. No bytecode is emitted to disk.
  bool semantic = false;
  // With `semantic`: record the inferred type of every unannotated
  // name-target initializer into analysisTypes (tooling inlay hints).
  // Analysis runs with its diagnostics in a scratch sink: published
  // diagnostics stay parse-level.
  bool analysis = false;
  // Strict-mode lint (design/ai_affinity_plan.md section 3.4): after a clean
  // parse, scan the token stream for duplicate top-level definitions,
  // snake_case top-level user identifiers, and unused imports. Findings are
  // WARNING-severity diagnostics; never errors.
  bool strict = false;
};

// Parse in-memory text. `name` labels diagnostics.
ParseOutcome ParseText(const std::string &text, const std::string &name, const ParseOptions &options = {});

// Read `path` (binary) and parse it. An unreadable file yields an outcome
// with a single error diagnostic and a null AST (no throw).
ParseOutcome ParseFile(const std::string &path, const ParseOptions &options = {});

}  // namespace frontend
}  // namespace lang

#endif  // __FRONTEND_FRONTEND_H__
