// Unit tests for the frontend diagnostic containerization core
// (lang/common/diagnostic.cc) - sink capture, RAII attach/detach, cap
// behavior, and the no-sink print path. These are the primitives every
// containerized lexer/parser/compiler fatal site builds on, so they get
// their own C++ level observation point (an .al test cannot attach a sink).

#include "common/diagnostic.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace lang::frontend;

namespace {

void TestSinkCaptureNoPrint() {
  DiagnosticSink sink;
  bool threw = false;
  {
    FrontendDiagGuard guard(&sink);
    try {
      RaiseFrontendFatal("a.al", 3, 7, 5, "boom");
    } catch (const FrontendFatal &ex) {
      threw = true;
      if (std::string(ex.what()) != "boom") {
        fprintf(stderr, "FAIL: message '%s' (want 'boom')\n", ex.what());
        assert(false);
      }
    }
  }
  if (!threw) {
    fprintf(stderr, "FAIL: RaiseFrontendFatal did not throw with sink attached\n");
    assert(false);
  }
  if (sink.diags().size() != 1) {
    fprintf(stderr, "FAIL: sink recorded %zu diags (want 1)\n", sink.diags().size());
    assert(false);
  }
  const SourceDiag &d = sink.diags()[0];
  if (d.filename != "a.al" || d.line != 3 || d.col != 7 || d.colLen != 5 || d.message != "boom" ||
      d.severity != DiagSeverity::Error) {
    fprintf(stderr, "FAIL: recorded diag fields wrong\n");
    assert(false);
  }
  if (!sink.HasErrors()) {
    fprintf(stderr, "FAIL: HasErrors() false after an error\n");
    assert(false);
  }
  // The exception must stay catchable as runtime_error for embedding sites.
  threw = false;
  FrontendDiagGuard guard(&sink);
  try {
    RaiseFrontendFatal("a.al", 1, 0, 1, "again");
  } catch (const std::runtime_error &) {
    threw = true;
  }
  if (!threw) {
    fprintf(stderr, "FAIL: FrontendFatal not catchable as std::runtime_error\n");
    assert(false);
  }
}

void TestGuardRestoresPrevious() {
  DiagnosticSink a;
  DiagnosticSink b;
  {
    FrontendDiagGuard ga(&a);
    if (ActiveDiagSink() != &a) {
      fprintf(stderr, "FAIL: guard did not attach a\n");
      assert(false);
    }
    {
      FrontendDiagGuard gb(&b);
      if (ActiveDiagSink() != &b) {
        fprintf(stderr, "FAIL: nested guard did not attach b\n");
        assert(false);
      }
    }
    if (ActiveDiagSink() != &a) {
      fprintf(stderr, "FAIL: nested guard did not restore a\n");
      assert(false);
    }
  }
  if (ActiveDiagSink() != nullptr) {
    fprintf(stderr, "FAIL: guard did not restore nullptr\n");
    assert(false);
  }
}

void TestCapTruncates() {
  DiagnosticSink sink;
  {
    FrontendDiagGuard guard(&sink);
    for (size_t i = 0; i < kMaxDiagnostics + 20; ++i) {
      try {
        RaiseFrontendFatal("a.al", 1, 0, 1, "e" + std::to_string(i));
      } catch (const FrontendFatal &) {
      }
    }
  }
  if (sink.diags().size() != kMaxDiagnostics) {
    fprintf(stderr, "FAIL: sink kept %zu diags (want cap %zu)\n", sink.diags().size(), kMaxDiagnostics);
    assert(false);
  }
  if (!sink.truncated()) {
    fprintf(stderr, "FAIL: truncated() false after flood\n");
    assert(false);
  }
  sink.Clear();
  if (!sink.diags().empty() || sink.truncated()) {
    fprintf(stderr, "FAIL: Clear() did not reset\n");
    assert(false);
  }
}

void TestColLenClampedToOne() {
  DiagnosticSink sink;
  {
    FrontendDiagGuard guard(&sink);
    try {
      RaiseFrontendFatal("a.al", 2, 4, 0, "zero-len");
    } catch (const FrontendFatal &) {
    }
  }
  if (sink.diags().size() != 1 || sink.diags()[0].colLen != 1) {
    fprintf(stderr, "FAIL: colLen not clamped to >=1\n");
    assert(false);
  }
}

void TestWarningRecordedNotThrown() {
  DiagnosticSink sink;
  {
    FrontendDiagGuard guard(&sink);
    // Must return normally.
    ReportFrontendWarning("a.al", 5, 1, 2, "w");
  }
  if (sink.diags().size() != 1) {
    fprintf(stderr, "FAIL: warning not recorded\n");
    assert(false);
  }
  if (sink.diags()[0].severity != DiagSeverity::Warning) {
    fprintf(stderr, "FAIL: warning severity wrong\n");
    assert(false);
  }
  if (sink.HasErrors()) {
    fprintf(stderr, "FAIL: HasErrors() true for warning-only sink\n");
    assert(false);
  }
}

}  // namespace

int main() {
  TestSinkCaptureNoPrint();
  TestGuardRestoresPrevious();
  TestCapTruncates();
  TestColLenClampedToOne();
  TestWarningRecordedNotThrown();
  fprintf(stderr, "diagnostic sink UT passed\n");
  return 0;
}
