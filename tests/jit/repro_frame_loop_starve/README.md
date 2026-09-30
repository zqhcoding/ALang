# repro_frame_loop_starve -- VM livelock + GC SIGSEGV hand-over case

Reported by the FreeAccess downstream project. Two failure modes observed on
the same build, both flaky individually but the livelock reproduces
deterministically with the driver below (6/6 on the reporter's machine).

## Symptoms

1. **Livelock**: after a few seconds of normal operation the app pins one
   core at ~100% and stops making progress entirely: no frame output, no
   input dispatch, no timer firing. Native samples (3s, all threads) show
   the main thread exclusively inside `VM::RunCoroSlice` ->
   `InstNewObject` -> `SlabAllocator::Free/Refill`, interleaved with
   repeated `VM::RunClassInit` and `MirrorMainModuleVar` frames. No other
   thread is runnable.
2. **SIGSEGV** (two dumps, identical shape): `GcCollector::DrainMarkStack`
   faulting at a safepoint entered from `VM::MnEnterSafepointIfRequested`
   -> `RunCoroUntilDone` -> `VM::Run`. The crash dump also shows a timer
   with `ctx=0x0 cb=0x0` in the dispatch queue (see error_dump_*.log).

## Evidence

- vm:debug log (`AL_LOG_MODULES=vm:debug`, `AL_LOG_FILE`): the per-instruction
  log **stops growing** the moment the app freezes while the CPU stays at
  100% - the loop that burns the core executes **without interpreter
  logging**, i.e. inside JIT-compiled trace code. The last logged
  instructions before the silence are a small `while` loop
  (`InstBinaryAdd 1 + 28`, `CompareLocalConstJumpFalse jumpTo=4`).
- `RunClassInit: X` starts equal completions (97/97 for TextStyle) - class
  inits complete; the loop re-runs *initializations* many times over the
  session, consistent with the sampled `RunClassInit` frames inside the hot
  slice.
- Native samples: `/tmp`-style evidence retained in the FreeAccess session;
  shape quoted in the driver comments.

## Suspect area

The interaction between JIT hot-loop tracing/back-edge tick yields and the
rest of the VM: once the app's frame loop goes hot and is traced, the loop
appears to stop yielding to the scheduler (starving timers/IO/input) and -
in the SIGSEGV variant - the GC safepoint/mark-stack path faults. The
`HandleJitSideExit` comment already documents an infinite-loop hazard class
around trace eviction and back-jump re-entry.

## Sharpest repro (zero interaction)

Booting the app and touching **nothing** reproduces the livelock in ~2
seconds (3/3 runs): the frame loop goes hot, gets traced, and the process
pins a core with zero further output. This makes the frame loop itself
(the `App.Run` while-loop in the ATUI application layer) the primary
suspect for the traced back-edge, independent of any widget or workload.

    cd ~/repo/freeaccess
    rm -rf .alc
    timeout 60 ~/repo/alang/output/bin/al /tmp/repro_idle_freeze.al

(driver for this shape: boot, then poll the output-stream length once per
second; a frozen run stops growing entirely)

## Reproducing

The livelock does **not** reproduce with a pure-stdlib loop (several shapes
tried: hot allocation loops with attribute stores + condition jumps, pty
poll + per-frame allocations + fps pacing, `co` + os.system completions -
all complete normally). It does reproduce deterministically with the
FreeAccess application running under the ATUI event loop, which is why this
case ships the real app as the workload:

    cd ~/repo/freeaccess
    rm -rf .alc tests/e2e/.alc
    AL_LOG_MODULES=vm:debug AL_LOG_FILE=/tmp/fa_vm.log \
      timeout 60 ~/repo/alang/output/bin/al tests/e2e/probe.al

`driver.al` in this directory is a copy of that probe: it boots the app in a
pty, sends one navigation key and one click, then measures whether the app
still produces output; when frozen it runs `sample <pid>` and prints
per-thread CPU. A frozen run pins the main thread at ~95% with zero output
growth; a healthy run keeps emitting frames.

Environment assumed: FreeAccess checkout at `~/repo/freeaccess`, ATUI
checkout at `~/repo/atui` (native libs via `AL_MODULE_PATH`), ALang binary
at `~/repo/alang/output/bin/al`.
