# M:N Flaky Triage & Debug Toolkit

How to track down low-probability failures in the parallel runtime (hangs,
lost wakeups, torn output, one-off SIGABRTs). Read this together with
`docs/agents/logging.md`.

## 执行形态（AL_CO_MN 三形态）

调试 M:N 问题前先确认执行形态。`AL_CO_MN=0` 是 single，只有主线程；`1` 或未设置
是 lazy，为默认形态，首个 `co` 会把并发度提升到 `AL_CO_MAXPROCS` 上限；`2` 是
eager，启动即满配。复现调度竞态用 `AL_CO_MN=2`，因为 eager 形态保证 worker 存在，
与提升时机无关。单 worker 对照用 `AL_CO_MN=0`。提升路径自身的竞态用
`AL_CO_SCHED_STRESS=on` 放大，守护用例是
tests/coroutine/test_mn_promotion_churn.al：在 churn（反复创建并丢弃对象）期间
由首个 spawn 触发提升。

## The tools

| Tool | Trigger | What it gives |
|---|---|---|
| Watchdog dump | automatic on hang (`AL_VM_WATCHDOG_TIMEOUT=<seconds>`, default 30; `AL_VM_WATCHDOG=off` disables it), or `kill -USR2 <pid>` for an on-demand dump that does not abort | Coroutine states, the event loop, worker native stacks (both worker containers: the pthread and std::thread paths), per-worker phase tags, GC stats (`al_watchdog_dump.log`). Three hang-abort checks are on by default and run at a 500ms real-time cadence: the stale-timer check, the quiescent blocking-pump check (the pump was entered with nothing armed and no coroutine made progress), and the VM-thread heartbeat-stall check (skipped while the VM thread is inside the pump; escalation through SIGURG preemption on POSIX, immediate dump and abort on Windows). A heartbeat stall while a GC barrier request is open with no collect in flight and the quorum short (`safepointCount_ < totalWorkers_`) is reported as `GC safepoint barrier straggler: quorum X/Y ...` instead of the generic stall wording. `AL_VM_STRAGGLER_SIM_MS=<ms>` is a test injection: the first worker stalls inside
the loop body (past the barrier arrival point, immune to SIGURG) for that duration.
This is the deterministic straggler (worker arriving late) case for
`test_co_safepoint_straggler_watchdog`.
`AL_VM_STRAGGLER_SIM_WAIT=1` routes the same stall through the real native
wait-point protocol (BeginNativeWait/EndNativeWait on the module API): the worker
counts as quiescent, rounds requested during the stall complete, and the process
survives. This is the case for `test_co_safepoint_wait_point_survives` (long inline
blocking syscalls inside modules are wrapped in the protocol; pool threads do not
use wait points). The heartbeat-stall check takes an in-flight collection into account: while a GC collect is running (the sweep runs on the VM thread with every executor parked, and SIGURG cannot interrupt it), escalation uses the collector's progress counter instead of the heartbeat. A collect that keeps advancing is waited for; a counter frozen for 120s aborts as a stuck collector. Burst-heap growth is bounded separately by the adaptive-threshold cap `AL_GC_MAX_THRESHOLD` (default 4M objects per round; the fixed mode of `AL_GC_THRESHOLD` is unaffected). |
| Coro trace | `AL_CO_TRACE=1` (stderr) | Logs every CoroBlock/CoroUnblock with the coroutine id, state, wait context, and REJECT reasons (non-WAITING, or a foreign context). This is the first place to look for lost wakeups. |
| Stress scheduling | `AL_CO_SCHED_STRESS=on` | Reduces slices to ~12-instruction micro-slices, forces hand-offs in the worker loop and main-thread slices, and lowers the sysmon preempt threshold to 100us (a preemption storm). It turns "1 failure in 100 runs" into "failure on most runs" of the same test. |
| SysMon scheduling knobs | `AL_CO_PREEMPT_MS` / `AL_CO_RETAKE_MS` | The preempt threshold (default 2ms): slices longer than it get SIGURG and end at the next cadence check. The retake threshold (default 100ms): an executor stuck in a long native call gets its local queue flushed to the global queue. `AL_CO_PREEMPT_MS=0` disables the whole sysmon observation pass (a debug escape hatch). |
| JIT escape hatch | `AL_JIT=0` | Disables trace recording. Run the failing test against the pure interpreter to tell a JIT fault from a runtime fault. |
| Abort forensics | automatic | `std::set_terminate` plus SIGABRT/SIGSEGV/SIGBUS handlers print the active exception, the thread id, and a native backtrace to stderr before the process dies, so a SIGABRT that used to leave empty stderr now leaves evidence. |
| Crash dump file | automatic | The full crash report is also written to a timestamped file - `<TMPDIR>/alang_crash/al_crash_<YYYYMMDD>T<HHMMSS>Z_<pid>.log` (the creation moment in the name is UTC, matching the header's `created:` line; `AL_CRASH_DUMP_DIR` overrides the directory). The header records the mode-defining environment (`env: AL_GC_MODE=... AL_CO_MN=... AL_CO_MAXPROCS=... AL_CO_SCHED_STRESS=... collectors=built|stripped`) raw via getenv. A fail-fast abort of the guiding kind (unknown `AL_GC_MODE`, or a collector-less build asked for cycle/full) appears in the dump as a bare direct abort with its stderr message lost; this line is what separates it from a real crash at triage time. Before the dump, the forensics entry restores the terminal if the app died in raw mode (`CrashRestoreTerminal`, both platforms), so a crash in a TUI app no longer leaves the shell without echo or line discipline; the atexit restore never runs for a process killed by a signal. A downstream app that never redirects stderr still leaves evidence on disk; Windows writes a timestamped `.dmp` minidump instead. The directory is pruned to the newest 20 dumps at process start. `AL_CRASH_DUMP_SELFTEST=1` runs the whole emitter chain at startup without dying and prints `[CRASH-SELFTEST] file=<path>` on stdout; use it to verify the plumbing in tests. |
| Fault-address dump | automatic (SIGSEGV/SIGBUS) | The report carries `si_addr`, the faulting `pc`, and a safe-read qword dump around the fault address (17 words, `<unmapped>` for the unreadable ones). A fault from a wild freelist pointer shows the corrupted node's neighbors in place: the surviving Slot tags, enum values, and pointers identify the writer directly. |
| Slab-op trace | automatic | `[CRASH] slab op:` names the faulting thread's most recent slab operation (cache-pop, refill-shared, refill-carve, free-push, surplus-return, malloc) with its bucket and node, plus the thread-cache lengths and the per-bucket shared-freelist heads. This localizes an allocator fault to one residency: thread cache, shared freelist, or fresh page. |
| VM frame snapshot | automatic | `[CRASH] vm frame:` names the coroutine slice that was executing on the faulting thread (coroutine id, function name, code index, pc, stack depth). This maps a crash on a worker thread to the exact ALang function. |
| GC round ring | automatic | `[CRASH] gc rounds:` replays the last 32 collections (freed count, shared-freelist walk size, page count) and `[CRASH] slab busts:` lists integrity-guard hits (canary, chain, cache, foreign-free) with timestamps. This shows whether the corruption predates the last GC round and which guard saw it first. |
| ThreadSanitizer | `bash build.sh -T` (Linux x86_64) | Deterministic data-race detection on the suite; it catches visibility and locking gaps that ASan cannot. Races from pool threads running ALang code around the GC safepoint are detectable by TSan only at this layer: the mark/mutate window is Slot corruption on a nanosecond scale, invisible to ASan probes. |
| Memory-forensics master switch | `AL_MEM_DEBUG=1/0` (default: on in debug and ASan builds, off in release) | The whole slab detector layer (slab-op ring, pop/free linkage checks, `[SLABDBL]`/stale-write probes, canary paint/check, ASan poison, integrity walks, trap quarantine, GC stats, and alloc-trace emitters) sits behind this one switch. The individual settings below adjust behavior within it and cannot force the layer on while the master switch is off. Release detection keys on `__OPTIMIZE__`/NDEBUG (the project's release flags do not define NDEBUG). The implementation lives in `lang/c/vm/memdbg.{h,cc}`; gc.h/gc.cc keep only the declarations and thin hot-path hooks. |
| Slab integrity walk | master-gated; `AL_SLAB_VERIFY=0/1` disables the chain walk | Every GC round walks the shared freelists (each node must live in a bucket page, and the chain length is bounded), and since the safepoint hook each arriving thread also walks its own cache chains (`[SLABCACHE]`); without it, the thread-cache residency would be invisible to the shared walk and to the `[8..64)` canary window. Every cache-pop also sanity-checks the linkage (8-aligned, within the page-span bounds; `[SLABPOP]`): a stale write into a cached slot's offset-0 linkage qword is caught at the first allocation that touches it, with a controlled dump of the poisoned slot's full bytes plus both neighbors, leaving the writer's bytes in place. Canary painting when a node enters the shared freelist (`AL_SLAB_POISON=0` opts out) catches stale writes through a 7-qword fingerprint of the surviving bytes. Guard hits are recorded in the crash-time slab-bust ring. |
| Slab page trap | `AL_SLAB_TRAP=1` (requires the master switch on) | Freed slots are quarantined and never reused. A page whose every slot is freed is set to read-only with mprotect(PROT_READ), so a stale write into any trapped slot faults in the writer's context, and the abort forensics print the writer's native backtrace plus the VM frame snapshot. Trapped pages return to circulation at the next GC round (the trapped memory is bounded to one round's free volume). Allocation and free pay one extra branch, plus one relaxed counter increment per free in trap mode. POSIX only; the crash dump carries the currently-protected page count (`slab trap:` line). Use it in downstream soak sessions to look for a writer that is still active. |
| ASan soak | `bash build.sh -A` + `tests/gc/mem_suite/run.sh` | Memory-safety and leak gating under stress workloads. NOTE: never mix ASan-instrumented test binaries with a non-instrumented runtime archive. The allocator interposition mismatch produces bad-free reports that are not real (a confirmed dead end during the safepoint-pool work). |
| VM log | `AL_LOG_LEVEL=debug AL_LOG_MODULES=vm:debug AL_LOG_OUTPUT=file AL_LOG_FILE=<base>` | The full dispatch trail (stdout park/drain/owner lines, spawn, block/unblock, JIT). File output keeps multi-process runs separable. |

## GC safepoint barrier diagnostics

A stuck quorum prints `sysmon: GC safepoint unreached for N ms -> preempt
broadcast` once per second. The dump/watchdog line carries
`safepointCount/totalWorkers/poolMembers/poolArrived/quorumReached`.
`totalWorkers` is the fixed executor set (main + workers; 1 in single-worker
mode, since the scheduler exists in every mode). `poolMembers/poolArrived`
count non-executor threads currently inside ALang execution
(`CallFunctionAndReturn` / `RunFunctionToCompletion` on module-API host
threads) versus those already parked at the barrier. Check these sources of
arrival delay: a callback stuck in a native call (per-instruction GcGuard
regions also defer arrival, but only for the duration of the guarded
intrinsic), a main thread parked inside a quiet event-loop pump (the GC
request pokes the loop via the stop fd, and a stuck pump points at the loop,
not the barrier), and pool threads that exited without leaving, which is a
count leak showing up as `poolMembers` staying above the live thread count.

## Triage playbook

1. **Reproduce with more events, not more time.** Re-run the failing test with
   `AL_CO_SCHED_STRESS=on` at the default worker count. A timing race that
   100 plain runs fail to trigger usually shows up within a handful of
   stressed runs. If it vanishes under stress, suspect starvation or
   ordering rather than a lost wakeup.
2. **Attribute JIT vs runtime.** Run the same test with `AL_JIT=0`. A behavior
   change means the compiled trace (guards, recorded pointer assumptions) is
   the problem. Read `docs/agents/jit-recorder-notes.md` next.
3. **Hangs: capture state, then stacks.** Check the watchdog dump first:
   whether the heartbeat is alive, which phase the workers are in, and whether
   the GC is collecting. Then run `sample <pid> 3` (macOS) while hung and map
   each thread to one of: the scheduler cv (idle, no work), a mutex (lock
   order issue), or RunCoroSlice (alive but stuck inside one call). Beware
   sampling the `timeout` wrapper instead of `al` (use `pgrep -x al`).
4. **Crashes (SIGABRT/SIGSEGV).** The abort forensics output goes to stderr;
   for pty/child scenarios redirect the child's stderr to a file
   (`sh -c 'al child.al 2>err.log ...'`). The timestamped crash dump file
   (`<TMPDIR>/alang_crash/`, newest 20 kept) carries the same report even
   when stderr was not redirected, so check it first on any machine that
   reproduces. The exception message plus backtrace identifies the failing
   primitive; the fault-address dump plus the slab/VM-frame traces localize
   it; pair them with the VM log around the abort.
   See the dedicated section below for the output format and a worked
   example.
5. **Multi-process cases (popen/pty children).** Give each process its own
   file log via the environment in the launch command (`AL_LOG_FILE=...`).
   Otherwise the stderr of pty children interleaves with the TUI stream.
6. **Bytecode cache hygiene.** After compiler changes, `rm -rf <dir>/.alc`
   for the affected tests; stale opcodes masquerade as runtime bugs. (Never
   delete stdlib/`.al/lib` pre-compiled caches.)

## Known-stress interactions

- `AL_CO_SCHED_STRESS=on` combined with aggressive GC (`AL_GC_THRESHOLD=1`)
  maximizes coverage but also maximizes false-positive timeouts. Raise the
  test's own deadlines or the runner timeout (`tests/run.sh` per-test budget
  is 30s) before drawing conclusions.
- ASan/Debug builds are 5-25x slower than Release. Never compare timings
  across build types (a phantom "26x regression" cost half a session).
  Confirm `build/CMakeCache.txt` `CMAKE_BUILD_TYPE` before benchmarking.
- File logging changes race timing: a repro that stalls at ~50% may pass
  6/6 with `AL_LOG_OUTPUT=file`, because the sink slows the hot paths and
  closes the window. Keep one unlogged repro loop for triggering and a logged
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

### Crash report sections (current format)

After the `[ABORT]` block (the symbolized backtrace goes to stderr; the raw
`pc=` list is in the file), the report continues with the `[CRASH]` traces.
All of them are mirrored to both stderr and the dump file:

```
[CRASH] why: SIGSEGV                                   <- repeated at file head with pid/thread/UTC
[CRASH] created: 2026-10-08T11:03:19Z (epoch 178..., steady 36595910 ms)
[CRASH] dump file: <TMPDIR>/.../alang_crash/al_crash_20261008_110319_5302.log
[CRASH] fault addr: 0x0000000102bc01c8                 <- si_addr (SEGV/SIGBUS only)
[CRASH] fault pc: 0x0000000102c875d0
[CRASH] mem around fault (qwords, safe-read):          <- 17 words; `<unmapped>` where unreadable
[CRASH]  +0000: 0x5afec0debaadf00d  <-- fault qword    <- e.g. a torn canary = writer fingerprint
[CRASH] slab op: cache-pop bucket=3 node=0x... reqSize=168   <- faulting thread's last slab op
[CRASH] thread cache lens: [0,0,3,128,0,...]
[CRASH] gc rounds (oldest first):                      <- last 32 collections
[CRASH]  seq=812 t=...ms freed=1204 sharedNodes=7527 pages=15
[CRASH] slab busts: none recorded                      <- or canary/chain/cache/foreign-free hits
[CRASH] vm frame: coro=42 hf=0x... fn=dispatcher (code type=2 idx=9 pc=118) stack=3/5 src=app.al
[CRASH] dispatching timer (in-flight | none in-flight; id=N completed): ...
  Watchers: / Timers: / Posted callbacks pending:      <- event-loop state (unchanged)
```

Decoding notes:

- `dispatching timer (none in-flight; id=N completed)` means the last timer
  dispatch finished normally (ctx/cb are cleared after the invoke, and the id
  is kept). It does not name a callback that crashed; only `in-flight` names a
  live callback.
- `slab op: cache-pop` plus a fault inside `GcNew`/`Refill` means a wild node
  in a thread cache or the shared freelist; the memory dump around the fault
  address then shows the stale-write fingerprint in place. When the pop-time
  linkage check catches it first, the report is a `[SLABPOP]` guard hit: the
  poisoned slot's full bytes are dumped (it is mapped), plus both neighbors,
  showing the writer's complete write and not just the wild pointer value. The
  `slab ops (last 16)` ring replays the faulting thread's recent
  alloc/free sequence leading into the fault.
- `vm frame` maps a worker crash to the ALang function. Pair it with the
  `[ABORT]` native backtrace (frame 3+).

### Self-test

`AL_CRASH_DUMP_SELFTEST=1 output/bin/al <any script>` runs the full emitter
chain at startup without dying and prints `[CRASH-SELFTEST] file=<path>` on
stdout. It is the plumbing check used by `tests/gc/test_gc_crash_dump_selftest.al`.

### Worked example

First real catch (kept verbatim from the hunt session): the nested
spawn-chain repro died with rc=139 and empty console output. The forensics
report above pinned `SIGSEGV` at `RunCoroSlice +2124` on the main thread
(`Run -> RunCoroUntilDone -> RunCoroSlice`), with no exception object: a raw
memory fault during the main coroutine's slice. This redirected the
investigation from "scheduler stall" to "memory corruption reachable from
the main-thread slice".

### Capturing it

- Console runs: stderr already carries it.
- pty/TUI children: `pty.spawn(["sh", "-c", "al repl.al 2>/tmp/err.log; ..."])`
  - the TUI stream corrupts interleaved stderr, so always redirect.
- popen children: same redirect inside the command string.
- The report is 8-20 lines; nothing else is printed, so the surrounding
  VM log (`AL_LOG_*`) provides the "what happened before".

### Composing with the watchdog

- The watchdog dump (`AL_VM_WATCHDOG=on`, `kill -USR1 <pid>`) gives VM-level
  state (coroutine states, worker phases, GC stats) for hangs.
- Abort forensics gives native evidence for crashes.
- For a crash-after-stall sequence both are relevant: watch the VM log for
  the stall, then read the forensics backtrace for the faulting frame.

### WaitForDispatchIdle liveness contract

`WaitForDispatchIdle` (event_loop.cc) waits for other dispatches to leave the
loop before a blocking pump or stop proceeds. It has no timeout by design:
every dispatch is expected to be finite (I/O callbacks, timers, unblocks).
If a dispatch itself blocks in `WaitForDispatchIdle`, the wait chain forms a
cycle and deadlocks. The dispatcher-cycle abort and the watchdog VM-thread
heartbeat stall check exist to catch this. When triaging a hang with all
workers in `WaitForDispatchIdle`, look for a dispatch that never returned
(its native stack is in the watchdog dump), not for a slow timer.

### Module shutdown latch

`LangModuleApi::IsVmShuttingDown` is a process-wide latch set at entry to
`~VM()` / `EmergencyReleaseAll()`. Detached module threads (async connect,
DNS, libhv workers, completion hub) capture the function pointer at submit
time and re-check before every post. After the latch is set they must free
only their own allocations and exit. If a post-shutdown crash backtrace shows
a module worker inside `PostEventLoopCallback`, the bug is a missing check.


## Live bug list (found by chaos testing, not yet fixed)

- `tests/coroutine/test_co_mn_chaos.al` (opt-in, `AL_CO_MN_CHAOS=on`) deadlocks.
  One worker gets stuck inside a native-call dispatch in `PushLangSlotScope`:
  the thread-local set of native-conversion strings keeps growing during a single
  call. The waitgroup join never completes, and the remaining workers sit idle
  on the scheduler cv. Evidence: a sample stack of the stuck thread
  (`InstCallMethod -> PushLangSlotScope -> __hash_table copy`), workers idle
  in `sched_->cv.wait`, and the main thread spinning in the RunCoroUntilDone
  pump with `stillWaiting=1`. Suspect: `s_langSlotOwnedStrings` growing without
  a bound within one native call in this workload (120 iters x mixed ops).
