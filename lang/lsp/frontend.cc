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

#include "lsp/frontend.h"

#include <fstream>

#include "compiler/compiler.h"

namespace lang {
namespace frontend {

void ParseOutcome::Close() {
  parser.reset();
  lexer.reset();
  module = nullptr;
  tokens = nullptr;
}

namespace {

// Shared parse core: attach the sink, run the (optionally recovering)
// parser, and harvest the AST/tokens. Never lets FrontendFatal escape.
void RunParse(ParseOutcome &outcome, const ParseOptions &options) {
  FrontendDiagGuard guard(&outcome.sink);
  outcome.parser->SetErrorRecovery(options.recovery);
  // Run the token scan first: a lexer-level fatal aborts here (one
  // diagnostic, no tokens, nothing to parse). The parser then runs over a
  // known-good token stream.
  try {
    outcome.tokens = &outcome.lexer->Tokens();
  } catch (const FrontendFatal &) {
    outcome.tokens = nullptr;
    outcome.module = nullptr;
    return;
  }
  try {
    outcome.module = outcome.parser->ParseCode();
  } catch (const FrontendFatal &) {
    outcome.module = nullptr;
  }
}

// Semantic pass for a clean parse: compile with the sink attached so fatal
// compile diagnostics are recorded instead of printed. Bytecode caches stay
// disabled (tooling never writes .alc files). With `diagnose` the compile
// diagnostics join the outcome; analysis-only runs compile into a scratch
// sink (the caller's diagnostics stay parse-level) and just harvest the
// recorded initializer types.
void RunSemanticPass(ParseOutcome &outcome, const ParseOptions &options, bool diagnose) {
  compiler::Compiler::SetBytecodeCacheEnabled(false);
  compiler::Compiler sema(outcome.parser.get(), false, false, false, false);
  sema.SetRecordTypes(options.analysis);
  DiagnosticSink scratch;
  DiagnosticSink *target = diagnose ? &outcome.sink : &scratch;
  FrontendDiagGuard guard(target);
  try {
    sema.Compile();
  } catch (const FrontendFatal &) {
    // Recorded by the sink; the outcome simply carries the diagnostic.
  }
  if (options.analysis) {
    for (const auto &rec : sema.RecordedTypes()) {
      AnalysisType at;
      at.line = rec.target->lineStart;
      at.colStart = rec.target->columnStart;
      at.colEnd = rec.target->columnEnd;
      at.type = rec.type;
      outcome.analysisTypes.push_back(std::move(at));
    }
    for (const auto &rec : sema.RecordedTokens()) {
      ParseOutcome::TokenRecord tr;
      tr.line = rec.line;
      tr.colStart = rec.colStart;
      tr.colEnd = rec.colEnd;
      tr.kind = static_cast<int>(rec.kind);
      outcome.tokenRecords.push_back(std::move(tr));
    }
  }
}

}  // namespace

ParseOutcome ParseText(const std::string &text, const std::string &name, const ParseOptions &options) {
  ParseOutcome outcome;
  outcome.source = text;
  outcome.lexer = std::make_unique<lexer::Lexer>(text.c_str(), name);
  outcome.parser = std::make_unique<parser::Parser>(outcome.lexer.get());
  RunParse(outcome, options);
  if (options.semantic && outcome.module != nullptr && !outcome.HasErrors()) {
    RunSemanticPass(outcome, options, /*diagnose=*/options.semantic && !options.analysis);
  }
  return outcome;
}

ParseOutcome ParseFile(const std::string &path, const ParseOptions &options) {
  ParseOutcome outcome;
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    outcome.sink.Add(SourceDiag(DiagSeverity::Error, path, 0, 0, 1, "fail to open file."));
    return outcome;
  }
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  return ParseText(text, path, options);
}

}  // namespace frontend
}  // namespace lang
