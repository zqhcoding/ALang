# M:N Flaky Triage & Debug Toolkit

How to hunt low-probability parallel-runtime failures (hangs, lost wakeups,
torn output, one-off SIGABRTs). Read together with `docs/agents/logging.md`.

## The tools

| Tool | Trigger | What it gives |
|---|---|---|
| Watchdog dump | `AL_VM_WATCHDOG=on` (+`AL_VM_WATCHDOG_IDLE_MS=<ms>`), or `kill -USR1 <pid>` | Coroutine states, event loop, worker native stacks, per-worker phase tags, GC stats (`al_watchdog_dump.log`). Non-aborting on USR1. |
| Coro trace | `AL_COROTRACE=1` (stderr) | Every CoroBlock/CoroUnblock with coro id, state, wait context, and REJECT reasons (non-WAITING / foreign ctx). The first place to look for lost wakeups. |
| Stress scheduling | `AL_SCHED_STRESS=on` | Shrinks every slice 8x + forces worker hand-offs (worker loop) and main-thread slices. Turns "1 failure in 100 runs" into "failure on most runs" of the SAME test. |
| JIT escape hatch | `AL_JIT=0` | Disables trace recording; run the failing test against the pure interpreter to attribute JIT-vs-runtime. |
| Abort forensics | automatic | `std::set_terminate` + SIGABRT/SIGSEGV/SIGBUS handlers print the active exception, thread id and a native backtrace to stderr before dying (the empty-stderr SIGABRT class now leaves evidence). |
| ThreadSanitizer | `bash build.sh -T` (Linux x86_64) | Deterministic data-race detection on the suite; catches visibility/locking gaps ASan cannot. |
| ASan soak | `bash build.sh -A` + `tests/gc/mem_suite/run.sh` | Memory-safety + leak gating under stress workloads. |
| VM log | `AL_LOG_LEVEL=debug AL_LOG_MODULES=vm:debug AL_LOG_OUTPUT=file AL_LOG_FILE=<base>` | Full dispatch trail (stdout park/drain/owner lines, spawn, block/unblock, JIT). FILE output keeps multi-process runs separable. |

## Triage playbook

1. **Reproduce wider, not longer.** Re-run the failing test with
   `AL_SCHED_STRESS=on` (and default worker count). A timing race that
   escapes 100 plain runs usually shows up within a handful of stressed runs.
   If it vanishes under stress, suspect starvation/ordering rather than a
   lost wakeup.
2. **Attribute JIT vs runtime.** Same test with `AL_JIT=0`. A behavior change
   means the compiled trace (guards, recorded pointer assumptions) is the
   problem - grab `docs/agents/jit-recorder-notes.md` next.
3. **Hangs: capture state, then stacks.** Watchdog dump first (heartbeat
   alive? workers at which phase? GC collecting?). Then `sample <pid> 3`
   (macOS) while hung - map threads to: scheduler cv (idle, no work), mutex
   (lock order issue), RunCoroSlice (alive but wedged in one call). Beware
   sampling the `timeout` wrapper instead of `al` (use `pgrep -x al`).
4. **Crashes (SIGABRT/SIGSEGV).** The abort forensics output goes to stderr;
   for pty/child scenarios redirect the child's stderr to a file
   (`sh -c 'al child.al 2>err.log ...'`). The exception message + backtrace
   identifies the failing primitive; pair with the VM log around the abort.
5. **Multi-process cases (popen/pty children).** Give EACH process its own
   file log via the launch command env (`AL_LOG_FILE=...`); stderr of pty
   children otherwise interleaves with the TUI stream.
6. **Bytecode cache hygiene.** After compiler changes, `rm -rf <dir>/.alc`
   for the affected tests; stale opcodes masquerade as runtime bugs. (Never
   delete stdlib/`.al/lib` pre-compiled caches.)

## Known-stress interactions

- `AL_SCHED_STRESS=on` + aggressive GC (`AL_GC_THRESHOLD=1`) maximizes
  coverage but also maximizes false-positive timeouts: raise the test's
  own deadlines or the runner timeout (`tests/run.sh` per-test budget is
  30s) before drawing conclusions.
- ASan/Debug builds are 5-25x slower than Release: NEVER compare timings
  across build types (a phantom "26x regression" cost half a session).
  Confirm `build/CMakeCache.txt` `CMAKE_BUILD_TYPE` before benchmarking.

## Live bug board (chaos found, not yet fixed)

- `tests/coroutine/test_mn_chaos.al` (opt-in, `AL_MN_CHAOS=on`) deadlocks:
  one worker wedges inside a native-call dispatch in `PushLangSlotScope`
  (the thread-local native-conversion string set ballooning during a single
  call), the waitgroup join never completes, remaining workers idle on the
  scheduler cv. Evidence: sample stack of the wedged thread
  (`InstCallMethod -> PushLangSlotScope -> __hash_table copy`), workers idle
  in `sched_->cv.wait`, main spinning in the RunCoroUntilDone pump with
  `stillWaiting=1`. Suspect: `s_langSlotOwnedStrings` growing unbounded
  within one native call in this workload (120 iters x mixed ops).
