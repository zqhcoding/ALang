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

#include "common/diagnostic.h"

#include "common/common.h"

namespace lang {
namespace frontend {

namespace {
// Per-thread active sink. The interpreter CLI never attaches one (fatal
// errors print + propagate to main, which exits); the language server and
// Frontend::Parse attach one per analysis to collect diagnostics without
// printing. Thread-local keeps concurrent embedder threads independent.
thread_local DiagnosticSink *gActiveDiagSink = nullptr;
}  // namespace

DiagnosticSink *ActiveDiagSink() { return gActiveDiagSink; }

void SetActiveDiagSink(DiagnosticSink *sink) { gActiveDiagSink = sink; }

void RaiseFrontendFatal(const std::string &filename, int line, int col, int colLen, const std::string &msg) {
  DiagnosticSink *sink = ActiveDiagSink();
  if (sink != nullptr) {
    sink->Add(SourceDiag(DiagSeverity::Error, filename, line, col, colLen < 1 ? 1 : colLen, msg));
    throw FrontendFatal(msg);
  }
  // CLI mode: byte-identical to the historical ReportError + exit path.
  // The caller (CLI top level) catches FrontendFatal and exits with
  // EXIT_FAILURE.
  ::ReportError(filename, line, col, colLen, msg);
  throw FrontendFatal(msg);
}

void RecordFrontendDiag(const std::string &filename, int line, int col, int colLen, const std::string &msg) {
  DiagnosticSink *sink = ActiveDiagSink();
  if (sink != nullptr) {
    sink->Add(SourceDiag(DiagSeverity::Error, filename, line, col, colLen < 1 ? 1 : colLen, msg));
  }
}

void ReportFrontendWarning(const std::string &filename, int line, int col, int colLen, const std::string &msg) {
  DiagnosticSink *sink = ActiveDiagSink();
  if (sink != nullptr) {
    sink->Add(SourceDiag(DiagSeverity::Warning, filename, line, col, colLen < 1 ? 1 : colLen, msg));
    return;
  }
  ::ReportWarning(filename, line, col, colLen, msg);
}

}  // namespace frontend
}  // namespace lang
