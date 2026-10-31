// Unit tests for the dead-object error contract (7251a292 semantics):
// a REF reaching a freed slab slot surfaces as a catchable C++ RuntimeError
// by default (AL_DEAD_REF_ACTION unset), the =abort action keeps the
// dump-then-_Exit(139) contract, and the UNREF side never throws from
// destructor context - it withholds the decrement instead.
//
// Heavy UT (needs_lang_obj): the detector rides the real slab allocator,
// GcNew/GcRef/GcUnref and the free-site canary paint (gc.cc + memdbg.cc in
// the language-runtime archive).
//
// Deterministic by construction: the test frees a live object (the canary
// paints at offset 8 under AL_DEAD_REF=1) and then touches the dead slot
// through the public GcRef/GcUnref paths - no race window needed.
// POSIX-only: the abort-contract case rides fork()/waitpid(). Windows gets
// the same SKIP print the resume_free UT uses (the throw/withhold contract
// stays covered by the POSIX gate).

#ifndef _WIN32

#include "vm/gc.h"

#include <sys/wait.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using lang::vm::GcCollector;
using lang::vm::GcHeader;
using lang::vm::GcNew;
using lang::vm::GcRef;
using lang::vm::GcString;
using lang::vm::GcUnref;

namespace {

// A freed slot under AL_DEAD_REF=1 carries the free-site canary at [8..16);
// the alloc path always writes the header (marked byte at offset 8), so the
// canary-intact check stays clean for freshly carved slots.
GcString *NewLiveString() {
  auto *s = GcNew<GcString>("dead_ref_throw_ut");
  GcRef(reinterpret_cast<lang::vm::GcHeader *>(s));
  return s;
}

void KillString(GcString *s) {
  // rc 1 -> 0: finalizer + child unrefs + free (canary painted)
  GcUnref(reinterpret_cast<lang::vm::GcHeader *>(s));
}

int TestAbortActionChild() {
  // Runs in a fork()ed child: setenv BEFORE the action static initializes
  // in this process image (the parent must not have touched BustDeadRef
  // before forking).
  setenv("AL_DEAD_REF", "1", 1);
  setenv("AL_DEAD_REF_ACTION", "abort", 1);
  auto *s = NewLiveString();
  KillString(s);
  GcRef(reinterpret_cast<lang::vm::GcHeader *>(s));  // must _Exit(139)
  return 0;                                          // reaching here is the failure shape
}

}  // namespace

int main() {
  // ---- case 1: the =abort action keeps the kill contract (fork-isolated;
  // must run before anything initializes the action static in the parent).
  {
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
      _Exit(TestAbortActionChild());
    }
    int status = 0;
    waitpid(pid, &status, 0);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 139);
    printf("case1 abort action: OK\n");
  }

  // ---- case 2: default action throws a catchable RuntimeError on the REF
  // side, naming the dead object.
  {
    setenv("AL_DEAD_REF", "1", 1);
    unsetenv("AL_DEAD_REF_ACTION");
    auto *s = NewLiveString();
    KillString(s);
    bool caught = false;
    std::string msg;
    try {
      GcRef(reinterpret_cast<lang::vm::GcHeader *>(s));
    } catch (const std::exception &e) {
      caught = true;
      msg = e.what();
    }
    assert(caught);
    assert(msg.find("object already freed") != std::string::npos);
    printf("case2 ref throws catchable: OK\n");
  }

  // ---- case 3: the UNREF side never throws - it withholds the decrement
  // (destructor context; a throw here would kill the process uncatchably).
  {
    auto *s = NewLiveString();
    KillString(s);
    GcUnref(reinterpret_cast<lang::vm::GcHeader *>(s));  // must not throw
    GcUnref(reinterpret_cast<lang::vm::GcHeader *>(s));  // repeat: still silent
    printf("case3 unref withholds silently: OK\n");
  }

  printf("dead_ref_throw_ut: all cases passed\n");
  return 0;
}

#else  // _WIN32

#include <cstdio>

int main() {
  std::printf("SKIP (posix-only): dead_ref_throw\n");
  return 0;
}

#endif  // _WIN32
