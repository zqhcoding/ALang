// Guard test: cycle-collector embed teardown crash (issue #199, expected RED).
//
// With the trial-deletion cycle collector enabled (AL_GC_CYCLE=1), candidate
// driven safepoint rounds crash the embed-host teardown with a heap
// corruption (double free, SIGBUS inside free()) while the VM is destroyed
// during C++ static destruction. The apy/pybind host hits it through its
// static shared_ptr<DALangPy>; this test drives the identical shape WITHOUT
// Python: forked children each compile a function through the compiler entry
// points, run it, stage the VM in a function-local static holder and call
// exit(0) - the VM then dies inside the child's __cxa_finalize pass.
//
//   RED (today): children die by SIGBUS inside the finalize pass; the suite
//                records FAIL until the root cause closes
//   GREEN (after the fix lands): every child exits 0, the suite passes
//
// The crash is timing-sensitive and does NOT reproduce under ASan or the
// memdbg forensics layer; the suite runs this UT against the release
// archive. Crash paths, variant matrix and the bisect record live in
// reviews/issues/issue_199_gc_cycle_embed_crash_20261022.md.

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "vm/vm.h"

#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
static void SetGuardEnv(const char *k, const char *v) { _putenv_s(k, v); }
#else
static void SetGuardEnv(const char *k, const char *v) { setenv(k, v, 1); }
#endif

namespace {

const char *kSource = R"(def run_check(x, y):
    print('hello world.\n')
    z = x * y
    z = z + x - y
    z = z / y
    return z
)";

// The holder whose destructor runs during the child's __cxa_finalize pass -
// the same window the pybind static shared_ptr<DALangPy> frees the VM in.
std::unique_ptr<lang::vm::VM> &StaticHolder() {
  static std::unique_ptr<lang::vm::VM> holder;
  return holder;
}

// One child's full lifecycle: compile -> run -> stage -> exit(0). Never
// returns; terminates the child process.
void GuardChild() {
  StaticHolder().reset([]() {
    // Same shape as LANG_API_Compile: the compiler is a stack object
    // destroyed when the lambda returns - the VM copies what it needs at
    // construction.
    lang::lexer::Lexer lexer(kSource);
    lang::parser::Parser parser(&lexer);
    parser.ParseCode();
    lang::compiler::Compiler compiler(&parser, true, false);
    compiler.Compile();
    return new lang::vm::VM(&compiler, true);
  }());
  std::vector<lang::vm::Argument> args;
  args.emplace_back(lang::vm::Slot::Int(12));
  args.emplace_back(lang::vm::Slot::Int(6));
  const lang::vm::Slot res = StaticHolder()->Run(args);
  // z/z yields a float: (12*6+12-6)/6 == 13.
  const double value = res.Type() == lang::vm::SlotFloat ? res.GetFloat() : static_cast<double>(res.GetInt());
  if (value != 13.0) {
    std::fprintf(stderr, "[GUARD] WRONG RESULT %g\n", value);
    std::_Exit(1);
  }
  std::printf("[GUARD] result=%g\n", value);
  std::printf("[GUARD] calling exit (VM dies in static destruction)\n");
  std::fflush(stdout);
  std::exit(0);
}

}  // namespace

int main() {
  // Cycle mode + candidate-driven rounds: fixed BEFORE the collector
  // singleton's mode switch initializes on first use (each child re-runs
  // main from the forked image with the env already set).
  SetGuardEnv("AL_GC_CYCLE", "1");
  SetGuardEnv("AL_GC_THRESHOLD", "1000");

  // Sanity: normal compile/run/destroy must always pass (a failure here is a
  // NEW regression beyond issue #199).
  {
    lang::vm::VM *vm = []() {
      lang::lexer::Lexer lexer(kSource);
      lang::parser::Parser parser(&lexer);
      parser.ParseCode();
      lang::compiler::Compiler compiler(&parser, true, false);
      compiler.Compile();
      return new lang::vm::VM(&compiler, true);
    }();
    std::vector<lang::vm::Argument> args;
    args.emplace_back(lang::vm::Slot::Int(12));
    args.emplace_back(lang::vm::Slot::Int(6));
    const lang::vm::Slot res = vm->Run(args);
    const double value = res.Type() == lang::vm::SlotFloat ? res.GetFloat() : static_cast<double>(res.GetInt());
    if (value != 13.0) {
      std::fprintf(stderr, "[GUARD] sanity WRONG RESULT %g\n", value);
      return 1;
    }
    delete vm;
    std::printf("[GUARD] sanity (normal teardown) ok\n");
  }

  // Guard: one forked child per iteration; each child tears the VM down in
  // the exit path. The crash is probabilistic (~2/3 per child), so the guard
  // requires a clean sweep to flip green.
  constexpr int kIterations = 8;
  int crashed = 0;
  for (int i = 0; i < kIterations; ++i) {
    const pid_t pid = fork();
    if (pid < 0) {
      std::fprintf(stderr, "[GUARD] fork failed\n");
      return 1;
    }
    if (pid == 0) {
      GuardChild();
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFSIGNALED(status)) {
      ++crashed;
      std::printf("[GUARD] child %d died by signal %d\n", i, WTERMSIG(status));
    } else if (WEXITSTATUS(status) != 0) {
      ++crashed;
      std::printf("[GUARD] child %d exited %d\n", i, WEXITSTATUS(status));
    }
  }
  std::printf("[GUARD] %d/%d children crashed in the exit teardown\n", crashed, kIterations);
  return crashed == 0 ? 0 : 1;
}
