// Unit tests for the exit leak canary embedder API (VM::SetGcLeakCanary /
// SetGcLeakCanaryReportPath): the census can be enabled without the
// AL_GC_LEAKCANARY env var, the report path override is honored verbatim,
// and the default-off gate stays silent.
//
// Heavy UT (needs_lang_obj): the canary rides the real GC heap, module
// namespace teardown and ReleaseAll in the language-runtime archive.

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "vm/gc.h"
#include "vm/vm.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>

using lang::compiler::Compiler;
using lang::lexer::Lexer;
using lang::parser::Parser;
using lang::vm::VM;

namespace {

// A mutual cycle with both refs dropped: rc mode never captures candidates,
// so the island survives to the teardown census (leak=2, one component).
const char *kLeakSource = R"(
class Node {
  next = void
}
a = Node()
b = Node()
a.next = b
b.next = a
a = 0
b = 0
)";

// Portability helper: MSVC has no POSIX setenv/unsetenv.
void SetEnvVar(const char *name, const char *value) {
#ifdef _WIN32
  (void)_putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

void UnsetEnvVar(const char *name) {
#ifdef _WIN32
  (void)_putenv_s(name, "");
#else
  unsetenv(name);
#endif
}

int RunScript(const char *source, const std::string &reportPath, bool enableCanary) {
  // The gate must come from the embedder API only.
  UnsetEnvVar("AL_GC_LEAKCANARY");
  SetEnvVar("AL_GC_MODE", "rc");
  auto *lexer = new Lexer(source);
  auto *parser = new Parser(lexer);
  parser->ParseCode();
  auto *compiler = new Compiler(parser, true, false);
  compiler->Compile();
  VM vm(compiler, true);
  if (enableCanary) {
    vm.SetGcLeakCanary(true);
    if (!reportPath.empty()) {
      vm.SetGcLeakCanaryReportPath(reportPath);
    }
  }
  vm.Run();
  return 0;
}

std::string ReadFile(const std::string &path) {
  FILE *f = std::fopen(path.c_str(), "r");
  if (f == nullptr) {
    return "";
  }
  std::string out;
  char buf[4096];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    out.append(buf, n);
  }
  std::fclose(f);
  return out;
}

}  // namespace

int main() {
  // ---- case 1: API-enabled canary honors the report path override ----
  {
    const std::string report = "/tmp/al_canary_ut_override.log";
    std::remove(report.c_str());
    RunScript(kLeakSource, report, true);
    const std::string text = ReadFile(report);
    if (text.empty()) {
      std::fprintf(stderr, "FAIL: override report missing at %s\n", report.c_str());
      assert(false);
    }
    if (text.find("# alang gc leak canary v1") == std::string::npos) {
      std::fprintf(stderr, "FAIL: version header missing\n");
      assert(false);
    }
    if (text.find("leak objects=2 components=1 islandMembers=2") == std::string::npos) {
      std::fprintf(stderr, "FAIL: mutual cycle not censused as a 2-member island:\n%s\n", text.c_str());
      assert(false);
    }
    std::remove(report.c_str());
  }

  // ---- case 2: no enable -> no report anywhere ----
  {
    const std::string report = "/tmp/al_canary_ut_off.log";
    std::remove(report.c_str());
    RunScript(kLeakSource, report, false);
    if (!ReadFile(report).empty()) {
      std::fprintf(stderr, "FAIL: report written without the canary enable\n");
      assert(false);
    }
  }

  std::printf("gc canary embedder API OK\n");
  return 0;
}
