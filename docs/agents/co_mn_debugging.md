# M:N Flaky Triage & Debug Toolkit

How to hunt low-probability parallel-runtime failures (hangs, lost wakeups,
torn output, one-off SIGABRTs). Read together with `docs/agents/logging.md`.

## The tools

| Tool | Trigger | What it gives |
|---|---|---|
| Watchdog dump | automatic on hang (`AL_VM_WATCHDOG_TIMEOUT=<seconds>`, default 30; `AL_VM_WATCHDOG=off` disables), or `kill -USR2 <pid>` for an on-demand non-aborting dump | Coroutine states, event loop, worker native stacks, per-worker phase tags, GC stats (`al_watchdog_dump.log`). Three default-on hang-abort checks at a 500ms real-time cadence: stale timer, quiescent blocking pump (pump entered with nothing armed and no coroutine progress), VM-thread heartbeat stall (skipped while pump-resident; SIGURG preemption escalation on POSIX, immediate dump+abort on Windows). |
| Coro trace | `AL_CO_TRACE=1` (stderr) | Every CoroBlock/CoroUnblock with coro id, state, wait context, and REJECT reasons (non-WAITING / foreign ctx). The first place to look for lost wakeups. |
| Stress scheduling | `AL_CO_SCHED_STRESS=on` | Collapses slices to ~12-instruction micro-slices + forces worker hand-offs (worker loop) and main-thread slices, and drops the sysmon preempt threshold to 100us (preemption storm). Turns "1 failure in 100 runs" into "failure on most runs" of the SAME test. |
| SysMon scheduling knobs | `AL_CO_PREEMPT_MS` / `AL_CO_RETAKE_MS` | Preempt threshold (default 2ms: slices over it get SIGURG and end at the next cadence check) and retake threshold (default 100ms: an executor frozen in a long native call gets its local queue flushed to the global queue). `AL_CO_PREEMPT_MS=0` disables the whole sysmon observation pass (debug escape hatch). |
| JIT escape hatch | `AL_JIT=0` | Disables trace recording; run the failing test against the pure interpreter to attribute JIT-vs-runtime. |
| Abort forensics | automatic | `std::set_terminate` + SIGABRT/SIGSEGV/SIGBUS handlers print the active exception, thread id and a native backtrace to stderr before dying (the empty-stderr SIGABRT class now leaves evidence). |
| ThreadSanitizer | `bash build.sh -T` (Linux x86_64) | Deterministic data-race detection on the suite; catches visibility/locking gaps ASan cannot. The GC-safepoint pool surface (pool-thread ALang execution) is TSan-detectable ONLY at this layer - the mark/mutate window is nanosecond-scale Slot tearing, invisible to ASan probes. |
| ASan soak | `bash build.sh -A` + `tests/gc/mem_suite/run.sh` | Memory-safety + leak gating under stress workloads. NOTE: never mix ASan-instrumented test binaries with a non-instrumented runtime archive - the allocator interposition mismatch fabricates bad-free reports (confirmed dead end during the safepoint-pool work). |
| VM log | `AL_LOG_LEVEL=debug AL_LOG_MODULES=vm:debug AL_LOG_OUTPUT=file AL_LOG_FILE=<base>` | Full dispatch trail (stdout park/drain/owner lines, spawn, block/unblock, JIT). FILE output keeps multi-process runs separable. |

## GC safepoint barrier diagnostics

A stuck quorum prints `sysmon: GC safepoint unreached for N ms -> preempt
broadcast` once per second. The dump/watchdog line carries
`safepointCount/totalWorkers/poolMembers/poolArrived/quorumReached`:
`totalWorkers` is the fixed executor set (main + workers; 1 in single-worker
mode - the scheduler exists in every mode), `poolMembers/poolArrived` count
non-executor threads currently inside ALang execution (`CallFunctionAndReturn`
/ `RunFunctionToCompletion` on module-API host threads) vs. already parked at
the barrier. Arrival delay sources to check: a callback stuck in a native
call (per-instruction GcGuard regions defer arrival too, but only for the
guarded intrinsic's duration), a main thread parked inside a quiet event-loop
pump (the GC request pokes the loop via the stop fd - a wedged pump points
at the loop, not the barrier), and pool threads that exited without leaving
(count leak - `poolMembers` stuck above the live thread count).

## Triage playbook

1. **Reproduce wider, not longer.** Re-run the failing test with
   `AL_CO_SCHED_STRESS=on` (and default worker count). A timing race that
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
   See the dedicated section below for the output format and a worked
   example.
5. **Multi-process cases (popen/pty children).** Give EACH process its own
   file log via the launch command env (`AL_LOG_FILE=...`); stderr of pty
   children otherwise interleaves with the TUI stream.
6. **Bytecode cache hygiene.** After compiler changes, `rm -rf <dir>/.alc`
   for the affected tests; stale opcodes masquerade as runtime bugs. (Never
   delete stdlib/`.al/lib` pre-compiled caches.)

## Known-stress interactions

- `AL_CO_SCHED_STRESS=on` + aggressive GC (`AL_GC_THRESHOLD=1`) maximizes
  coverage but also maximizes false-positive timeouts: raise the test's
  own deadlines or the runner timeout (`tests/run.sh` per-test budget is
  30s) before drawing conclusions.
- ASan/Debug builds are 5-25x slower than Release: NEVER compare timings
  across build types (a phantom "26x regression" cost half a session).
  Confirm `build/CMakeCache.txt` `CMAKE_BUILD_TYPE` before benchmarking.
- File logging changes race timing: a repro that stalls at ~50% may pass
  6/6 with `AL_LOG_OUTPUT=file` (the sink slows the hot paths and closes
  the window). Keep one unlogged repro loop for triggering and a logged
  one for evidence, and treat "stops reproducing under logging" as a
  Heisenbug signal, not a fix.

## Abort forensics

`lang/cli/main.cc` `InstallAbortForensics()` (POSIX; Windows uses its
`SetUnhandledExceptionFilter` crash reporter) installs, before any VM work:

- `std::set_terminate` handler - fires on uncaught C++ exceptions on ANY
  thread (worker threads included: a `std::system_error` escaping a thread
  proc is the classic silent SIGABRT) and on `noexcept` violations.
- SIGABRT / SIGSEGV / SIGBUS handlers (`SA_RESETHAND|SA_NODEFER`) - fire on
  raw signals where no C++ exception object exists.

Handlers only use async-crash-safe calls (`backtrace_symbols_fd`, `write`,
`_Exit`), so they work even when the faulting thread holds allocator locks.

### Output format

```
[ABORT] ========== TERMINATE ==========
[ABORT] why: SIGSEGV                                  <- terminate / SIGABRT / SIGSEGV / SIGBUS
[ABORT] thread id: 1face2180                          <- pthread_self (match against watchdog worker list)
[ABORT] pid: 4800
[ABORT] exception: none (direct abort/assert)         <- or the exception's what() text
[ABORT] --- backtrace (8 frames) ---
0   al   ..._ZL19PrintAbortBacktracePKc + 52          <- the handler itself (skip)
1   al   ...AlangSigSegvHandleri + 20                 <- the handler (skip)
2   libsystem_platform.dylib ..._sigtramp + 56        <- signal trampoline (skip)
3   al   ...VM::RunCoroSliceEPNS0_9HeapFrameEi + 2124 <- THE FAILING FRAME
4   al   ...VM::RunCoroUntilDone ... + 1748           <- callers reconstruct the path
...
[ABORT] ========== END ==========
```

Read it as: `why` classifies the failure, `exception:` separates C++
exceptions (message usually names the primitive) from raw memory faults
(backtrace is the only evidence), and frame 3+ is the failing code path.

### Worked example

First real catch (kept verbatim from the hunt session): the nested
spawn-chain repro died with rc=139 and EMPTY console output. The forensics
report above pinned `SIGSEGV` at `RunCoroSlice +2124` on the MAIN thread
(`Run -> RunCoroUntilDone -> RunCoroSlice`), no exception object - a raw
memory fault during the main coroutine's slice, which redirected the
investigation from "scheduler stall" to "memory corruption reachable from
the main-thread slice".

### Capturing it

- Console runs: stderr already carries it.
- pty/TUI children: `pty.spawn(["sh", "-c", "al repl.al 2>/tmp/err.log; ..."])`
  - the TUI stream corrupts interleaved stderr, so ALWAYS redirect.
- popen children: same redirect inside the command string.
- The report is 8-20 lines; nothing else is printed, so the surrounding
  VM log (`AL_LOG_*`) provides the "what happened before".

### Composing with the watchdog

- Watchdog dump (`AL_VM_WATCHDOG=on`, `kill -USR1 <pid>`) = VM-level state
  (coroutine states, worker phases, GC stats) for HANGS.
- Abort forensics = native evidence for CRASHES.
- For a crash-after-stall sequence both are relevant: watch the VM log for
  the stall, then read the forensics backtrace for the faulting frame.

### WaitForDispatchIdle liveness contract

`WaitForDispatchIdle` (event_loop.cc) waits for OTHER dispatches to leave the
loop before a blocking pump / stop proceeds. It has NO timeout by design:
every dispatch is expected to be finite (I/O callbacks, timers, unblocks).
If a dispatch itself blocks in `WaitForDispatchIdle` (cycle) the wait chain
deadlocks — this is what the dispatcher-cycle abort and the watchdog VM-thread
heartbeat stall check exist to catch. When triaging a wedge with all workers
in `WaitForDispatchIdle`, look for a dispatch that never returned (native
stack in the watchdog dump), not for a slow timer.

### Module shutdown latch

`LangModuleApi::IsVmShuttingDown` is set at `~VM()` / `EmergencyReleaseAll()`
entry (process-wide latch). Detached module threads (async connect, DNS,
libhv workers, completion hub) capture the fn pointer at submit time and
re-check before every post; after the latch they must free only their OWN
allocations and exit. If a post-shutdown crash backtrace shows a module
worker inside `PostEventLoopCallback`, the missing check is the bug.


## Live bug board (chaos found, not yet fixed)

- `tests/coroutine/test_co_mn_chaos.al` (opt-in, `AL_CO_MN_CHAOS=on`) deadlocks:
  one worker wedges inside a native-call dispatch in `PushLangSlotScope`
  (the thread-local native-conversion string set ballooning during a single
  call), the waitgroup join never completes, remaining workers idle on the
  scheduler cv. Evidence: sample stack of the wedged thread
  (`InstCallMethod -> PushLangSlotScope -> __hash_table copy`), workers idle
  in `sched_->cv.wait`, main spinning in the RunCoroUntilDone pump with
  `stillWaiting=1`. Suspect: `s_langSlotOwnedStrings` growing unbounded
  within one native call in this workload (120 iters x mixed ops).
