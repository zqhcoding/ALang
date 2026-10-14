// Alternate signal stack registration for crash forensics.
//
// Stack-overflow faults (deep native recursion, e.g. an unbounded nested
// wait-drive pump) fault ON the exhausted stack's guard page. A handler that
// runs on the faulting stack re-faults there (the dump writer's first
// formatted write lands on the guard page) and the process dies with empty
// forensics - the zero-diagnostics crash class. sigaltstack reserves a
// private stack per thread so SA_ONSTACK handlers survive stack exhaustion
// and at least the one-line dump lands.
#pragma once

#ifndef _WIN32

#include <signal.h>
#include <stdlib.h>
#include <sys/mman.h>

namespace lang {

// Register the calling thread's alternate signal stack. Idempotent per
// thread; safe to call from every thread prologue (main, M:N workers, pool
// execs). The allocation is intentionally never freed - it must stay valid
// for the thread's lifetime and threads are bounded.
//
// The stack must be a dedicated mmap, not malloc: ASan's AsanThread::Destroy
// munmaps whatever address sigaltstack reports when a pthread exits. A
// malloc'd stack is not page-aligned, so that unmap fails with EINVAL and
// the process aborts at every thread exit under ASan. A dedicated mmap is
// page-aligned and solely owned by the altstack, making ASan's teardown
// unmap legitimate.
inline void RegisterSignalAltStack() {
  static thread_local bool registered = false;
  if (registered) {
    return;
  }
  // 256KB: comfortably above MINSIGSTKSZ - the dump path runs
  // backtrace_symbols_fd plus formatted writes, which need real headroom.
  constexpr size_t kAltStackSize = 256 * 1024;
  void *stack = mmap(nullptr, kAltStackSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (stack == MAP_FAILED) {
    return;
  }
  stack_t ss;
  ss.ss_sp = stack;
  ss.ss_size = kAltStackSize;
  ss.ss_flags = 0;
  if (sigaltstack(&ss, nullptr) == 0) {
    registered = true;
  } else {
    munmap(stack, kAltStackSize);
  }
}

}  // namespace lang

#else

namespace lang {

// Alternate signal stacks are a POSIX forensic hardening; Windows crash
// dumps go through the OS unwinder instead, so registration is a no-op and
// every thread prologue can call it unconditionally.
inline void RegisterSignalAltStack() {}

}  // namespace lang

#endif  // !_WIN32
