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

// Frontend diagnostic containerization (docs/design/als.md M1). The lexer,
// parser and compiler historically reported fatal errors with
// ReportError(...) + exit(EXIT_FAILURE), which kills the process on the
// first defect - unusable inside a long-lived language-server process that
// must survive broken inputs and answer the next request.
//
// This header introduces the containerized equivalent:
//   - SourceDiag: one diagnostic (severity, span, message).
//   - DiagnosticSink: collects diagnostics; attached per-thread via
//     FrontendDiagGuard (RAII). When attached, RaiseFrontendFatal records
//     and throws WITHOUT printing (the caller renders diags itself).
//   - FrontendFatal: the exception replacing exit(). Derives from
//     std::runtime_error so existing eval/embedding catch sites keep
//     working.
//
// CLI compatibility contract: with NO sink attached, RaiseFrontendFatal
// prints through ReportError exactly like the old exit sites and then
// throws; the CLI catches FrontendFatal at top level and returns
// EXIT_FAILURE. Byte-identical stdout + exit code.

#ifndef __COMMON_DIAGNOSTIC_H__
#define __COMMON_DIAGNOSTIC_H__

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace lang {
namespace frontend {

enum class DiagSeverity {
  Error,
  Warning,
  Hint,
};

// One source diagnostic. Line/col/colLen use the frontend convention:
// 1-based line, 0-based byte column, byte length (colLen >= 1).
struct SourceDiag {
  DiagSeverity severity = DiagSeverity::Error;
  std::string filename;
  int line = 0;
  int col = 0;
  int colLen = 1;
  std::string message;
  // Stage-classified error code ("AL1001"/"AL2001"/"AL2002"/...) captured at
  // collection time; empty for diagnostics without a code.
  std::string code;

  SourceDiag() = default;
  SourceDiag(DiagSeverity sev, std::string fname, int l, int c, int cl, std::string msg)
      : severity(sev), filename(std::move(fname)), line(l), col(c), colLen(cl), message(std::move(msg)) {}
};

// Cap on diagnostics collected per parse/compile (docs/design/als.md: error
// recovery upper bound). Guards a broken-input flood from exhausting memory
// in the server.
constexpr size_t kMaxDiagnostics = 50;

class DiagnosticSink {
 public:
  DiagnosticSink() = default;

  void Add(const SourceDiag &diag) {
    if (diags_.size() >= kMaxDiagnostics) {
      truncated_ = true;
      return;
    }
    diags_.push_back(diag);
  }

  const std::vector<SourceDiag> &diags() const { return diags_; }
  bool truncated() const { return truncated_; }
  bool HasErrors() const {
    for (const auto &d : diags_) {
      if (d.severity == DiagSeverity::Error) {
        return true;
      }
    }
    return false;
  }
  void Clear() {
    diags_.clear();
    truncated_ = false;
  }

 private:
  std::vector<SourceDiag> diags_;
  bool truncated_ = false;
};

// Fatal frontend error (lexer/parser/compiler). Derives from
// std::runtime_error so embedding contexts that already catch
// runtime_error from a non-exiting parse (eval, debug.printExpr) keep
// catching it unchanged.
class FrontendFatal : public std::runtime_error {
 public:
  explicit FrontendFatal(const std::string &msg) : std::runtime_error(msg) {}
};

// Diagnostic stage classification for the [ALxxxx] error-code prefix
// (design/ai_affinity_plan.md): 1xxx lex/parse, 2xxx compile semantics,
// 3xxx runtime. The prefix lands at LINE START so text-pattern tooling
// matching "file:line:col: <class>: <msg>" keeps matching. Per-stage
// codes are stable tooling contracts; finer per-message codes arrive
// with a message registry.
enum class DiagStage { LexParse, Compile, Runtime };

void SetDiagStage(DiagStage stage);
DiagStage CurrentDiagStage();

// "AL1001"-style code (no brackets/space) for the current stage.
std::string DiagStageCode();

// "[AL1001] " style prefix for the current stage (with trailing space),
// or "" when unset.
std::string DiagStageCodePrefix();

// RAII stage set/restore for component entry points (lexer, parser,
// compiler, VM run).
class DiagStageGuard {
 public:
  explicit DiagStageGuard(DiagStage stage) : prev_(CurrentDiagStage()) { SetDiagStage(stage); }
  ~DiagStageGuard() { SetDiagStage(prev_); }

  DiagStageGuard(const DiagStageGuard &) = delete;
  DiagStageGuard &operator=(const DiagStageGuard &) = delete;

 private:
  DiagStage prev_;
};

// The per-thread active sink. Nullptr = CLI mode (print + throw, the
// historical ReportError + exit behavior minus the exit).
DiagnosticSink *ActiveDiagSink();
void SetActiveDiagSink(DiagnosticSink *sink);

// RAII attach/detach of a sink for the current thread.
class FrontendDiagGuard {
 public:
  explicit FrontendDiagGuard(DiagnosticSink *sink) : prev_(ActiveDiagSink()) { SetActiveDiagSink(sink); }
  ~FrontendDiagGuard() { SetActiveDiagSink(prev_); }

  FrontendDiagGuard(const FrontendDiagGuard &) = delete;
  FrontendDiagGuard &operator=(const FrontendDiagGuard &) = delete;

 private:
  DiagnosticSink *prev_;
};

// Record + raise one fatal frontend diagnostic. With an active sink the
// diagnostic is recorded and the exception carries the message; without one
// the diagnostic is printed through ReportError (byte-identical to the old
// print+exit path) before the throw. [[noreturn]] mirrors exit().
[[noreturn]] void RaiseFrontendFatal(const std::string &filename, int line, int col, int colLen,
                                     const std::string &msg);

// Record a diagnostic into the attached sink WITHOUT throwing: recovery
// paths use it for defects they resync past on their own (the non-recovery
// pipeline raises those through RaiseFrontendFatal instead). No-op
// without a sink (the CLI path never recovers).
void RecordFrontendDiag(const std::string &filename, int line, int col, int colLen, const std::string &msg);

// Warning counterpart: records into an attached sink (no print - the sink
// owner renders it), otherwise prints via ReportWarning. Never throws.
void ReportFrontendWarning(const std::string &filename, int line, int col, int colLen, const std::string &msg);

}  // namespace frontend
}  // namespace lang

#endif  // __COMMON_DIAGNOSTIC_H__
