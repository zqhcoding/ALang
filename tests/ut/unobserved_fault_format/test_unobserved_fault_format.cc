// Unit tests for the unobserved-fault eager-print position convention
// (VM::FormatUnobservedFaultLine, the line MarkUnobservedFault prints): the
// format must follow the ReportError line<=0 contract - a position-less
// fault (faultLineno <= 0, e.g. the honest-cancel DONE conversion) renders
// "file: class: message" instead of dressing the missing position up as
// "file:0:0: class: message". The positioned format stays
// "file:line:col: class: message".
//
// The print fires on internal completion paths no .al program can reach
// (the fault is marked before any observer registers), so the tests drive
// the formatter through the UnobservedFaultTestAccess friend seam on
// hand-built fault frames.

#include "vm/vm.h"
#include "vm/coro_types.h"

#include <cassert>
#include <cstdio>
#include <string>

using lang::vm::VM;

namespace lang {
namespace vm {
// Friend seam declared in vm.h. Defined here (and only here).
struct UnobservedFaultTestAccess {
  static std::string Format(const VM &vm, const HeapFrame *hf) { return vm.FormatUnobservedFaultLine(hf); }
};
}  // namespace vm
}  // namespace lang

static lang::compiler::Code MakeModuleCode() {
  lang::compiler::Code module;
  module.type = lang::compiler::CodeModule;
  module.name = "main";
  return module;
}

static lang::vm::HeapFrame *MakeFaultFrame(const char *msg, const char *cls, ssize_t lineno, int col,
                                           const char *file) {
  lang::vm::HeapFrame *hf = new lang::vm::HeapFrame();
  hf->faulted = true;
  hf->faultMessage = msg;
  hf->faultClassName = cls;
  hf->faultFilename = file;
  hf->faultLineno = lineno;
  hf->faultColStart = col;
  return hf;
}

static void TestPositionlessFaultOmitsZeroZero() {
  VM vm(std::vector<lang::compiler::Code>{MakeModuleCode()}, "<unobserved-fault-ut>");
  lang::vm::HeapFrame *hf = MakeFaultFrame("coroutine cancelled", "CancelledError", 0, 0, "");
  std::string out = lang::vm::UnobservedFaultTestAccess::Format(vm, hf);
  // Entry filename fallback + no ":0:0" dressing.
  assert(out == "<unobserved-fault-ut>: CancelledError: coroutine cancelled\n");
  std::printf("  PASS: position-less fault prints file: class: message\n");
  delete hf;
}

static void TestPositionedFaultKeepsLineCol() {
  VM vm(std::vector<lang::compiler::Code>{MakeModuleCode()}, "<unobserved-fault-ut>");
  lang::vm::HeapFrame *hf = MakeFaultFrame("boom", "RuntimeError", 12, 7, "svc.al");
  std::string out = lang::vm::UnobservedFaultTestAccess::Format(vm, hf);
  assert(out == "svc.al:12:7: RuntimeError: boom\n");
  std::printf("  PASS: positioned fault keeps file:line:col\n");
  delete hf;
}

static void TestPlainClassFallback() {
  VM vm(std::vector<lang::compiler::Code>{MakeModuleCode()}, "<unobserved-fault-ut>");
  // Empty class name falls back to RuntimeError; empty filename falls back
  // to the entry script; both stay in the position-less shape.
  lang::vm::HeapFrame *hf = MakeFaultFrame("fault msg", "", 0, 0, "");
  std::string out = lang::vm::UnobservedFaultTestAccess::Format(vm, hf);
  assert(out == "<unobserved-fault-ut>: RuntimeError: fault msg\n");
  std::printf("  PASS: empty class/file fall back inside the position-less shape\n");
  delete hf;
}

int main() {
  TestPositionlessFaultOmitsZeroZero();
  TestPositionedFaultKeepsLineCol();
  TestPlainClassFallback();
  std::printf("unobserved-fault format tests passed\n");
  return 0;
}
