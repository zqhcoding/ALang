# M:N Flaky Triage & Debug Toolkit

How to hunt low-probability parallel-runtime failures (hangs, lost wakeups,
torn output, one-off SIGABRTs). Read together with `docs/agents/logging.md`.

## 执行形态（AL_CO_MN 三形态）

调试 M:N 问题前先确认形态：`AL_CO_MN=0` single（仅主线程）、`1`/未设 lazy（默认——
首个 `co` 提升到 `AL_CO_MAXPROCS` 上限）、`2` eager（启动即满配）。复现调度竞态用
`AL_CO_MN=2`（eager 保证 worker 存在，与提升时机无关）；单 worker 对照用
`AL_CO_MN=0`。提升路径自身的竞态用 `AL_CO_SCHED_STRESS=on` + churn 中首 spawn 的
守护用例（tests/coroutine/test_mn_promotion_churn.al）放大。

## The tools

| Tool | Trigger | What it gives |
|---|---|---|
| Watchdog dump | automatic on hang (`AL_VM_WATCHDOG_TIMEOUT=<seconds>`, default 30; `AL_VM_WATCHDOG=off` disables), or `kill -USR2 <pid>` for an on-demand non-aborting dump | Coroutine states, event loop, worker native stacks (both worker containers - pthread and std::thread paths), per-worker phase tags, GC stats (`al_watchdog_dump.log`). Three default-on hang-abort checks at a 500ms real-time cadence: stale timer, quiescent blocking pump (pump entered with nothing armed and no coroutine progress), VM-thread heartbeat stall (skipped while pump-resident; SIGURG preemption escalation on POSIX, immediate dump+abort on Windows). A heartbeat stall while a GC barrier request is open with no collect in flight and the quorum short (`safepointCount_ < totalWorkers_`) is reported as `GC safepoint barrier straggler: quorum X/Y ...` instead of the generic stall wording. `AL_VM_STRAGGLER_SIM_MS=<ms>` is a test injection: the first worker stalls inside
the loop body (past the barrier arrival point, SIGURG-immune) for that duration -
the deterministic straggler shape for `test_co_safepoint_straggler_watchdog`.
`AL_VM_STRAGGLER_SIM_WAIT=1` routes the same stall through the real native
wait-point protocol (BeginNativeWait/EndNativeWait on the module API): the worker
counts as quiescent, rounds requested during the stall complete, and the process
survives - the shape for `test_co_safepoint_wait_point_survives` (long inline
blocking syscalls in modules are wrapped in the protocol; pool members are not
wait-pointed). The heartbeat-stall check is collect-aware: while a GC collect is in flight (the sweep runs on the VM thread with every executor parked - SIGURG cannot interrupt it), escalation keys on the collector's progress counter instead of the heartbeat (an advancing collect is held; a counter frozen 120s aborts as a wedged collector). Burst-heap growth is bounded separately by the adaptive-threshold cap `AL_GC_MAX_THRESHOLD` (default 4M objects per round; `AL_GC_THRESHOLD` fixed mode unaffected). |
| Coro trace | `AL_CO_TRACE=1` (stderr) | Every CoroBlock/CoroUnblock with coro id, state, wait context, and REJECT reasons (non-WAITING / foreign ctx). The first place to look for lost wakeups. |
| Stress scheduling | `AL_CO_SCHED_STRESS=on` | Collapses slices to ~12-instruction micro-slices + forces worker hand-offs (worker loop) and main-thread slices, and drops the sysmon preempt threshold to 100us (preemption storm). Turns "1 failure in 100 runs" into "failure on most runs" of the SAME test. |
| SysMon scheduling knobs | `AL_CO_PREEMPT_MS` / `AL_CO_RETAKE_MS` | Preempt threshold (default 2ms: slices over it get SIGURG and end at the next cadence check) and retake threshold (default 100ms: an executor frozen in a long native call gets its local queue flushed to the global queue). `AL_CO_PREEMPT_MS=0` disables the whole sysmon observation pass (debug escape hatch). |
| JIT escape hatch | `AL_JIT=0` | Disables trace recording; run the failing test against the pure interpreter to attribute JIT-vs-runtime. |
| Abort forensics | automatic | `std::set_terminate` + SIGABRT/SIGSEGV/SIGBUS handlers print the active exception, thread id and a native backtrace to stderr before dying (the empty-stderr SIGABRT class now leaves evidence). |
| Crash dump file | automatic | The full crash report is ALSO written to a timestamped file - `<TMPDIR>/alang_crash/al_crash_<YYYYMMDD>T<HHMMSS>Z_<pid>.log` (creation moment in the name is UTC, matching the header's `created:` line; `AL_CRASH_DUMP_DIR` overrides the dir). The header echoes the mode-defining env (`env: AL_GC_MODE=... AL_CO_MN=... AL_CO_MAXPROCS=... AL_CO_SCHED_STRESS=... collectors=built|stripped`) raw via getenv - a fail-fast guiding abort (unknown `AL_GC_MODE`, collector-less build requesting cycle/full) lands in the dump as a bare direct-abort with its stderr message lost, and this line is the fact separating it from a real crash at triage time. Before the dump, the forensics entry restores the terminal if the app died in raw mode (`CrashRestoreTerminal`, both platforms) - a TUI app's crash no longer strands the shell without echo or line discipline; the atexit restore never runs on signal-killed processes. A downstream app that never redirects stderr still leaves evidence on disk; Windows writes a timestamped `.dmp` minidump instead. The dir is pruned to the newest 20 dumps at process start. `AL_CRASH_DUMP_SELFTEST=1` runs the whole emitter chain non-fatally at startup and prints `[CRASH-SELFTEST] file=<path>` on stdout - use it to verify the plumbing in tests. |
| Fault-address dump | automatic (SIGSEGV/SIGBUS) | The report carries `si_addr`, the faulting `pc`, and a safe-read qword dump around the fault address (17 words, `<unmapped>` for unreadable ones). A wild freelist pointer fault shows the corrupt node's neighbors in place - surviving Slot tags / enum values / pointers directly characterize the writer. |
| Slab-op trace | automatic | `[CRASH] slab op:` names the faulting thread's most recent slab operation (cache-pop / refill-shared / refill-carve / free-push / surplus-return / malloc) with bucket + node, plus the thread-cache lens and per-bucket shared-freelist heads. This is what localizes an allocator fault to a residency (thread cache vs shared freelist vs fresh page). |
| VM frame snapshot | automatic | `[CRASH] vm frame:` names the coroutine slice that was executing on the faulting thread (coro id, function name, code index, pc, stack depth) - maps a worker-thread crash to the exact ALang function. |
| GC round ring | automatic | `[CRASH] gc rounds:` replays the last 32 collections (freed count, shared-freelist walk size, page count) and `[CRASH] slab busts:` lists integrity-guard hits (canary / chain / cache / foreign-free) with timestamps - shows whether corruption predates the last GC round and which guard saw it first. |
| ThreadSanitizer | `bash build.sh -T` (Linux x86_64) | Deterministic data-race detection on the suite; catches visibility/locking gaps ASan cannot. The GC-safepoint pool surface (pool-thread ALang execution) is TSan-detectable ONLY at this layer - the mark/mutate window is nanosecond-scale Slot tearing, invisible to ASan probes. |
| Memory-forensics master switch | `AL_MEM_DEBUG=1/0` (default: on in debug + ASan builds, off in release) | The whole slab detector layer (slab-op ring, pop/free linkage checks, `[SLABDBL]`/stale-write probes, canary paint/check, ASan poison, integrity walks, trap quarantine, GC stats and alloc-trace emitters) sits behind one switch; the individual knobs below refine within it and cannot force the layer on when the master is off. Release detection keys on `__OPTIMIZE__`/NDEBUG (the project's release flags do not define NDEBUG). Implementation lives in `lang/c/vm/memdbg.{h,cc}`; gc.h/gc.cc keep only the declarations and thin hot-path hooks. |
| Slab integrity walk | master-gated; `AL_SLAB_VERIFY=0/1` disables the chain walk | Every GC round walks the SHARED freelists (node must live in a bucket page, chain bounded) and, since the safepoint hook, each arriving thread walks its OWN cache chains (`[SLABCACHE]`) - the thread-cache residency is invisible to the shared walk and to the `[8..64)` canary window. Every cache-pop additionally sanity-checks the linkage (8-aligned + page-span bounds; `[SLABPOP]`): a stale write into a cached slot's offset-0 linkage qword is caught at the FIRST allocation that touches it, with a controlled dump of the poisoned slot's FULL slot bytes plus both neighbors - the writer's bytes in place. Canary paint on shared freelist entry (`AL_SLAB_POISON=0` opts out) catches stale writes with a 7-qword surviving-byte fingerprint. Busts are recorded in the crash-time slab-bust ring. |
| Slab page trap | `AL_SLAB_TRAP=1` (requires the master switch on) | Freed slots are quarantined (no reuse); a page whose every slot is freed is mprotect(PROT_READ)'d - a stale write into any trapped slot faults IN THE WRITER'S CONTEXT, and the abort forensics print the writer's native backtrace plus the VM frame snapshot. Trapped pages return to circulation at the next GC round (memory bounded to one round's free volume); alloc/free pay one branch and, in trap mode, one relaxed counter add per free. POSIX only; the crash dump carries the currently-protected page count (`slab trap:` line). Use it for downstream soak sessions hunting a live writer. |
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
   (`sh -c 'al child.al 2>err.log ...'`). The timestamped crash dump file
   (`<TMPDIR>/alang_crash/`, newest 20 kept) carries the same report even
   when stderr was not redirected - check it first on any machine that
   reproduces. The exception message + backtrace identifies the failing
   primitive; the fault-address dump + slab/VM-frame traces localize it;
   pair with the VM log around the abort.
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

### Crash report sections (current format)

After the `[ABORT]` block (symbolized backtrace on stderr; raw `pc=` list in
the file), the report continues with the `[CRASH]` traces - all mirrored to
both stderr and the dump file:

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

- `dispatching timer (none in-flight; id=N completed)` means the LAST timer
  dispatch finished normally (ctx/cb are cleared post-invoke, the id is
  kept) - it does NOT name a callback that crashed. Only `in-flight` names a
  live callback.
- `slab op: cache-pop` + a fault inside `GcNew`/`Refill` = a wild node in a
  thread cache or the shared freelist; the mem dump around the fault address
  then shows the stale-write fingerprint in place. When the pop-time linkage
  check catches it first, the report is a `[SLABPOP]` bust: the poisoned
  slot's FULL bytes are dumped (it is mapped), plus both neighbors - the
  writer's complete write, not just the wild pointer value. The
  `slab ops (last 16)` ring replays the faulting thread's recent
  alloc/free sequence leading into the fault.
- `vm frame` maps a worker crash to the ALang function - pair it with the
  `[ABORT]` native backtrace (frame 3+).

### Self-test

`AL_CRASH_DUMP_SELFTEST=1 output/bin/al <any script>` runs the full emitter
chain at startup without dying and prints `[CRASH-SELFTEST] file=<path>` on
stdout - the plumbing check used by `tests/gc/test_gc_crash_dump_selftest.al`.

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
