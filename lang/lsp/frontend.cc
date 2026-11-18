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

#include <algorithm>
#include <fstream>
#include <unordered_map>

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

// Strict-mode lint (design/ai_affinity_plan.md section 3.4): a token-scan
// over the parsed file for three warning families --
//   1. duplicate top-level function definitions (the later one silently
//      wins at runtime)
//   2. snake_case top-level user identifiers (PascalCase is the canonical
//      form, SPEC 23.2; builtin-API camelCase is unaffected)
//   3. unused imports (the bound name never appears again after the
//      import statement)
// Warnings only -- never errors -- so strict mode never breaks a build.
void RunStrictLint(ParseOutcome &outcome) {
  using namespace compiler;
  const auto &tokens = *outcome.tokens;
  const std::string &filename = outcome.name();
  // Route findings into the outcome's sink (JSON diagnostics); without a
  // sink the warning helpers would print directly.
  FrontendDiagGuard guard(&outcome.sink);
  struct TopDef {
    std::string name;
    size_t tokenIdx;
    int line;
    int col;
  };
  std::vector<TopDef> topDefs;
  std::unordered_map<std::string, int> defCount;
  // imports: (bound name, import-keyword token index, line, col)
  struct ImportDecl {
    std::string bound;
    size_t kwIdx;
    int line;
    int col;
  };
  std::vector<ImportDecl> imports;
  int depth = 0;
  for (size_t i = 0; i < tokens.size(); ++i) {
    const auto &tok = tokens[i];
    if (tok.type == TokenType_Separator) {
      if (tok.data.sp == SpId_LeftBrace) {
        ++depth;
        continue;
      }
      if (tok.data.sp == SpId_RightBrace) {
        --depth;
        continue;
      }
    }
    if (tok.type == TokenType_Keyword && tok.data.kw == KwId_function && depth == 0) {
      // Top-level definition head: function NAME (
      size_t j = i + 1;
      while (j < tokens.size() && tokens[j].type == TokenType_Separator) {
        ++j;
      }
      if (j < tokens.size() && tokens[j].type == TokenType_Identifier) {
        const std::string &defName = tokens[j].name;
        topDefs.push_back({defName, i, tokens[j].lineStart, tokens[j].columnStart});
        ++defCount[defName];
        i = j;
      }
      continue;
    }
    if (tok.type == TokenType_Keyword && tok.data.kw == KwId_import && depth == 0) {
      // Import head: import PATH[/PATH...][.symbol][: init(...)] [as ALIAS].
      // Newlines are not tokens, so the head scan stops at the first token
      // the import grammar cannot continue: any non-`as` keyword, or a
      // separator/operator outside the path symbol set. The bound name is
      // the alias when present, else the LAST identifier of the path
      // (module namespace rule / symbol import, SPEC 13.1).
      size_t j = i + 1;
      std::string pathTail;
      std::string alias;
      for (; j < tokens.size(); ++j) {
        const auto &t = tokens[j];
        if (t.type == TokenType_Identifier) {
          pathTail = t.name;  // keep the last segment seen
          continue;
        }
        if (t.type == TokenType_Operator) {
          continue;  // '/' path separators between segments
        }
        if (t.type == TokenType_Separator && (t.data.sp == SpId_Dot || t.data.sp == SpId_Colon)) {
          continue;  // symbol path dot and the initializer colon
        }
        if (t.type == TokenType_Keyword && t.data.kw == KwId_as) {
          ++j;
          while (j < tokens.size() && tokens[j].type != TokenType_Identifier) {
            ++j;
          }
          if (j < tokens.size()) {
            alias = tokens[j].name;
          }
        }
        break;  // anything else ends the import head
      }
      imports.push_back({alias.empty() ? pathTail : alias, i, tok.lineStart, tok.columnStart});
      i = j > i ? j - 1 : i;  // resume the scan after the consumed head
      continue;
    }
  }
  // 1 + 2: duplicate definitions and snake_case names.
  for (const auto &def : topDefs) {
    if (defCount[def.name] > 1) {
      frontend::ReportFrontendWarning(filename, def.line, def.col, std::max<int>(1, static_cast<int>(def.name.size())),
                                      "function '" + def.name + "' is defined more than once at the top level; " +
                                        "the later definition silently wins");
      --defCount[def.name];  // report once per duplicate
    }
    if (def.name.find('_') != std::string::npos) {
      frontend::ReportFrontendWarning(filename, def.line, def.col, std::max<int>(1, static_cast<int>(def.name.size())),
                                      "user functions use PascalCase (spec 23.2): '" + def.name + "'");
    }
  }
  // 3: unused imports -- the bound name never appears as an identifier
  // after its import statement (excluding the import line itself).
  for (const auto &imp : imports) {
    if (imp.bound.empty()) {
      continue;
    }
    bool used = false;
    for (size_t i = imp.kwIdx + 1; i < tokens.size(); ++i) {
      if (tokens[i].type == TokenType_Identifier && tokens[i].name == imp.bound && tokens[i].lineStart != imp.line) {
        used = true;
        break;
      }
    }
    if (!used) {
      frontend::ReportFrontendWarning(filename, imp.line, imp.col, 1,
                                      "import '" + imp.bound + "' is never used; consider removing it");
    }
  }
}

// Semantic pass for a clean parse: compile with the sink attached so fatal
// compile diagnostics are recorded instead of printed. Bytecode caches stay
// disabled (tooling never writes .alc files). With `diagnose` the compile
// diagnostics join the outcome; analysis-only runs compile into a scratch// sink (the caller's diagnostics stay
// parse-level) and just harvest the recorded initializer types.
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
  if (options.strict && outcome.tokens != nullptr) {
    RunStrictLint(outcome);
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
