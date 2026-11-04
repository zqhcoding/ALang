// Unit tests for the native-boundary exception conversion contract:
// a native call surface (class factory here, module functions/methods by
// the same conversion pattern) throwing a non-ALang C++ exception must
// surface to ALang as a catchable RuntimeError instead of terminating the
// process; the designed ALang error flow (typed api errors) passes through
// unchanged; an unknown non-std throw converts to the unknown-error form;
// and an uncaught conversion exits cleanly (rc=1) rather than aborting.
//
// Heavy UT (needs_lang_obj): rides the real VM dispatch, compiler and GC
// archive (same build contract as tests/ut/gc_cycle_embed). POSIX-only:
// the uncaught case asserts the exit-code contract through fork()/waitpid()
// (the catchable cases run forked too, so every case fails independently).

#ifndef _WIN32

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "native/native_class.h"
#include "parser/parser.h"
#include "vm/vm.h"

#include <sys/wait.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

using lang::native::NativeClassDef;
using lang::native::NativeClassRegistry;
using lang::vm::Argument;
using lang::vm::Slot;

namespace {

// Factory variants: each throws from inside the native boundary.
enum class BoomKind {
  StdException,    // std::runtime_error -> converts to RuntimeError
  TypedLangError,  // lang::vm::TypeError -> passes through as the typed error
  NonStdThrow,     // `throw 42` -> converts to the unknown-error RuntimeError
};

[[noreturn]] void BoomFactory(const std::vector<Slot> &args, const std::string &filename, int lineno, int colStart,
                              int colLen, BoomKind kind) {
  (void)args;
  (void)filename;
  (void)lineno;
  (void)colStart;
  (void)colLen;
  switch (kind) {
    case BoomKind::StdException:
      throw std::runtime_error("boom-from-factory");
    case BoomKind::TypedLangError:
      throw lang::vm::TypeError("boom-typed", "native_exc_bridge_ut", 1, 1, 1);
    case BoomKind::NonStdThrow:
      throw 42;
  }
  std::abort();
}

void RegisterBoom(BoomKind kind) {
  NativeClassRegistry::Instance().Clear();
  NativeClassRegistry::Instance().Register(
    {"Boom",
     {},
     [kind](const std::vector<Slot> &args, const std::string &filename, int lineno, int colStart, int colLen) -> Slot {
       BoomFactory(args, filename, lineno, colStart, colLen, kind);
     }});
}

// Compile + run one snippet. Never returns: Run() reports uncaught errors
// with exit(1), and ALang exit() terminates with the requested code.
void RunChild(const char *src) {
  lang::lexer::Lexer lexer(src);
  lang::parser::Parser parser(&lexer);
  parser.ParseCode();
  lang::compiler::Compiler compiler(&parser);
  compiler.Compile();
  lang::vm::VM vm(&compiler, false);
  std::vector<Argument> emptyArgs;
  vm.Run(emptyArgs);
  // Run returning normally (script ended without exit) - count as failure
  // for these cases: every snippet ends in exit() or an uncaught error.
  std::_Exit(9);
}

// Fork + run one case; returns the child's waitpid status.
int RunCase(const char *src, BoomKind kind) {
  pid_t pid = fork();
  assert(pid >= 0);
  if (pid == 0) {
    RegisterBoom(kind);
    RunChild(src);
    std::_Exit(9);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return status;
}

bool ExitedWith(int status, int code) { return WIFEXITED(status) && WEXITSTATUS(status) == code; }

}  // namespace

int main() {
  // The catch bodies only SET a marker and exit AFTER the try: an exit()
  // inside a catch body throws SystemExit, which the same try's subsequent
  // catch clauses deliver (the uncaught SystemExit then honors the code) -
  // keeping the marker outside makes the asserted code unambiguous.

  // Case 1: std::runtime_error from the factory converts to a catchable
  // RuntimeError (the fs.scandir crash class). Old behavior: SIGABRT.
  const int stdCase = RunCase(
    "r = \"\"\ntry {\n  o = Boom()\n} catch e {\n  r = \"caught\"\n}\nif r == \"caught\" {\n  exit(0)\n}\nexit(3)\n",
    BoomKind::StdException);
  assert(ExitedWith(stdCase, 0));

  // Case 2: the designed ALang typed error flow passes through unchanged -
  // the TypeError filter matches, the generic filter must not.
  const int typedCase = RunCase(
    "r = \"\"\ntry {\n  o = Boom()\n} catch e : TypeError {\n  r = \"typed\"\n} catch e {\n  r = \"generic\"\n}\nif r "
    "== \"typed\" {\n  exit(0)\n}\nexit(3)\n",
    BoomKind::TypedLangError);
  assert(ExitedWith(typedCase, 0));

  // Case 3: a non-std, non-lang throw converts to the unknown-error form
  // and stays catchable.
  const int nonStdCase = RunCase(
    "r = \"\"\ntry {\n  o = Boom()\n} catch e {\n  r = \"caught\"\n}\nif r == \"caught\" {\n  exit(0)\n}\nexit(3)\n",
    BoomKind::NonStdThrow);
  assert(ExitedWith(nonStdCase, 0));

  // Case 4: uncaught, the conversion reports and exits cleanly (rc=1) -
  // never a signal abort.
  const int uncaughtCase = RunCase("o = Boom()\n", BoomKind::StdException);
  assert(ExitedWith(uncaughtCase, 1));

  std::printf("native_exc_bridge: all cases passed\n");
  return 0;
}

#else

#include <cstdio>

int main() {
  std::printf("SKIP (POSIX-only): the exit-code contract rides fork()/waitpid()\n");
  return 0;
}

#endif  // _WIN32
