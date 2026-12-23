// Unit tests for policy injection through the C++ embedder surface. A host
// that embeds the interpreter constructs vm::VM and installs a capability
// policy before the first run; no command line and no environment variable
// take part. The tests pin that the installed policy gates the run, that a
// granted path lets the same call through, that the child-environment
// verdict follows the policy, and that the effective policy digest is a
// stable function of the policy.
//
// Each scenario runs in a forked child (one VM per process, the embed shape
// the gc_cycle_embed guard established). POSIX only: the Windows UT round
// skips this suite.

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "vm/vm.h"

#include <sys/wait.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
static void SetEnvDefault(const char *k, const char *v) { _putenv_s(k, v); }
#else
static void SetEnvDefault(const char *k, const char *v) { setenv(k, v, 0); }
#endif

namespace {

const std::string kProbeDir = std::filesystem::canonical(std::filesystem::temp_directory_path()).string();
const std::string kProbeFile = kProbeDir + "/embedder_policy_probe.txt";
const char *kDigestOut = "";

std::unique_ptr<lang::vm::VM> CompileProgram(const std::string &source) {
  lang::lexer::Lexer lexer(source.c_str());
  lang::parser::Parser parser(&lexer);
  parser.ParseCode();
  lang::compiler::Compiler compiler(&parser, true, false);
  compiler.Compile();
  return std::unique_ptr<lang::vm::VM>(new lang::vm::VM(&compiler, true));
}

// Returns 1 when the gated write was refused, 0 when it went through.
int WriteProbe(const lang::vm::CapabilityPolicy &policy) {
  std::error_code ec;
  std::filesystem::remove(kProbeFile, ec);
  const std::string source = "import fs\n\nfunction probe() {\n  threw = false\n  try {\n    fs.writeFile(\"" +
                             kProbeFile +
                             "\", \"x\")\n  } catch e {\n    threw = true\n  }\n  if threw {\n    return 1\n  }\n"
                             "  return 0\n}\n";
  auto vm = CompileProgram(source);
  vm->SetCapabilityPolicy(policy);
  const lang::vm::Slot res = vm->Run({});
  assert(res.Type() == lang::vm::SlotInt);
  return static_cast<int>(res.GetInt());
}

lang::vm::CapabilityPolicy DenyingPolicy() {
  lang::vm::CapabilityPolicy policy;
  policy.enabled = true;
  // Importing a native module is a gated call as well; the host policy
  // names what the run may load.
  policy.nativeAll = true;
  return policy;
}

void RemoveProbeFile() {
  std::error_code ec;
  std::filesystem::remove(kProbeFile, ec);
}

void TestDenyDefaultRefusesWrite() {
  RemoveProbeFile();
  assert(WriteProbe(DenyingPolicy()) == 1);
  std::printf("  PASS: an embedded deny-default policy refuses the write\n");
}

void TestGrantedDirectoryAllowsWrite() {
  RemoveProbeFile();
  lang::vm::CapabilityPolicy policy = DenyingPolicy();
  policy.fsWritePaths.push_back(kProbeDir);
  assert(WriteProbe(policy) == 0);
  assert(std::filesystem::exists(kProbeFile));
  RemoveProbeFile();
  std::printf("  PASS: a granted directory lets the write through\n");
}

void TestNoPolicyKeepsDefaultBehavior() {
  RemoveProbeFile();
  assert(WriteProbe(lang::vm::CapabilityPolicy{}) == 0);
  assert(std::filesystem::exists(kProbeFile));
  RemoveProbeFile();
  std::printf("  PASS: a VM without a policy keeps the default behavior\n");
}

void TestChildEnvironmentVerdict() {
  {
    const auto vm = CompileProgram("import fs\n\nfunction probe() { return 0 }");
    assert(vm->MayInheritEnv("HOME"));
  }
  std::printf("  PASS: a run without a policy hands every variable to children\n");
}

void TestChildEnvironmentVerdictUnderPolicy() {
  const auto vm = CompileProgram("import fs\n\nfunction probe() { return 0 }");
  lang::vm::CapabilityPolicy policy = DenyingPolicy();
  vm->SetCapabilityPolicy(policy);
  assert(!vm->MayInheritEnv("HOME"));
  policy.envReadNames.push_back("HOME");
  vm->SetCapabilityPolicy(policy);
  assert(vm->MayInheritEnv("HOME"));
  assert(!vm->MayInheritEnv("USER"));
  std::printf("  PASS: the verdict follows the env.read rules of the policy\n");
}

void WriteDigest(bool extraGrant) {
  lang::vm::CapabilityPolicy policy = DenyingPolicy();
  policy.fsWritePaths.push_back(kProbeDir);
  if (extraGrant) {
    policy.envReadNames.push_back("HOME");
  }
  const auto vm = CompileProgram("import fs\n\nfunction probe() { return 0 }");
  vm->SetCapabilityPolicy(policy);
  std::ofstream out(kDigestOut);
  out << vm->PolicyDigest() << "\n";
  std::printf("  PASS: digest written\n");
}

std::string ReadText(const std::string &path) {
  std::ifstream in(path);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return text;
}

}  // namespace

int main() {
  // The probes import the fs native module; a suite run places this binary
  // outside the bin/../lib layout, so point the module loader at the repo's
  // deployed stdlib (the suite always runs from the repo root).
  SetEnvDefault("AL_MODULE_PATH", "output/lib");
#if defined(_WIN32)
  std::printf("SKIP embedder_policy UT (fork-based scenarios are POSIX-only)\n");
  return 0;
#else
  std::printf("embedder_policy UT\n");
  std::fflush(stdout);
  struct Scenario {
    const char *name;
    void (*fn)();
  };
  const Scenario scenarios[] = {
    {"deny-default", TestDenyDefaultRefusesWrite},
    {"granted-directory", TestGrantedDirectoryAllowsWrite},
    {"no-policy", TestNoPolicyKeepsDefaultBehavior},
    {"verdict-ungated", TestChildEnvironmentVerdict},
    {"verdict-policy", TestChildEnvironmentVerdictUnderPolicy},
  };
  int failed = 0;
  for (const Scenario &scenario : scenarios) {
    std::fflush(stdout);
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
      scenario.fn();
      std::fflush(stdout);
      std::_Exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (status != 0) {
      ++failed;
      std::printf("  FAIL: %s\n", scenario.name);
    }
  }

  // The digest is a pure function of the effective policy: two runs with the
  // same policy agree, and an extra grant changes it.
  const std::string digestDir = kProbeDir + "/embedder_policy_digest";
  std::error_code ec;
  std::filesystem::remove_all(digestDir, ec);
  std::filesystem::create_directories(digestDir, ec);
  for (int variant = 0; variant < 3; ++variant) {
    const std::string out = digestDir + "/" + std::to_string(variant) + ".txt";
    kDigestOut = out.c_str();
    std::fflush(stdout);
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
      WriteDigest(variant == 2);
      std::fflush(stdout);
      std::_Exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (status != 0) {
      ++failed;
      std::printf("  FAIL: digest variant %d\n", variant);
    }
  }
  const std::string first = ReadText(digestDir + "/0.txt");
  const std::string second = ReadText(digestDir + "/1.txt");
  const std::string granted = ReadText(digestDir + "/2.txt");
  std::filesystem::remove_all(digestDir, ec);
  if (first.empty() || first != second || first == granted) {
    ++failed;
    std::printf("  FAIL: digest stability\n");
  } else {
    std::printf("  PASS: the policy digest is stable and grant-sensitive\n");
  }
  if (failed != 0) {
    std::printf("embedder_policy UT: %d scenario(s) FAILED\n", failed);
    return 1;
  }
  std::printf("embedder_policy UT: all scenarios passed\n");
  return 0;
#endif
}
