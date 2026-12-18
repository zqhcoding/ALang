# ThreadSanitizer on macOS arm64 (Local TSan Hunt)

How to build and drive TSan on this machine (Apple arm64, Apple clang 21) to
hunt the scheduler/GC race family. The CMake gate still says "Linux x86_64
only". That restriction is stale for current toolchains. This doc records the
working procedure and the findings. Read it together with
`docs/agents/co_mn_debugging.md`.

## Status

- Apple clang 21 (`clang-2100.3.34.2`) ships `libclang_rt.tsan_osx_dynamic.dylib`
  for arm64 (check: `dirname $(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib)`).
  The runtime loads and produces actionable reports on Apple Silicon. This was
  verified by running the FreeAccess app boot and the suite binaries under TSan.
- The `elseif(APPLE)` branch in the root `CMakeLists.txt` still rejects TSan
  outright. This goes back to older Apple TSan runtimes, which were
  x86_64-only. The patch below is deliberately kept out of the tree until the
  owner decides on relaxing the gate. Apply it manually for each session.

## Build recipe

1. Patch the gate (local only; revert before committing anything else):

   ```python
   # CMakeLists.txt, inside if(ENABLE_TSAN): replace the elseif(APPLE) block
   #   message(FATAL_ERROR "ThreadSanitizer is not supported on Apple arm64; ...")
   # with the same add_compile_options/add_link_options pair the POSIX branch uses.
   ```

2. Full build:

   ```
   PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -T
   ```

   `PYTHON_BIN` matters: the build's py smoke step imports `_py.cpython-39-darwin.so`,
   which links the TSan runtime. The CommandLineTools system Python refuses to load it
   ("Sanitizer load violates platform policy"). That is the same platform policy that
   makes ASan require the Homebrew interpreter. Without `PYTHON_BIN` the build reports
   rc=1 at that step even though `lang` linked fine. When that happens, `output/bin/al`
   is already fresh: check its mtime instead of re-running.

3. Incremental: `bash build.sh -i -T` reuses the TSan cache. The same py-check
   caveat applies.

4. Restore the release build afterwards with `bash build.sh` (FULL, not `-i`:
   an incremental build keeps the cached build type and only prints a warning).
   A TSan binary left in `output/bin/al` silently skews every later timing
   measurement, suite round, and benchmark.

## Pitfalls

| Pitfall | Detail |
|---|---|
| `output/bin/al` overwrite | There is a single build directory, so `-T` replaces the release binary. Suite and benchmark gates must run on a restored release build. |
| py-check rc=1 | The system Python reports "Sanitizer load violates platform policy". This is not a compile error. Set `PYTHON_BIN`, or accept the binary from the failed run after verifying its mtime. |
| Speed | ~5-10x slowdown. Widen the `timeout` budgets. Suite categories take minutes instead of seconds. |
| Report volume | A cold boot of a real app can emit several warnings. Use `TSAN_OPTIONS=halt_on_error=0` to enumerate them all in one run. |
| Runtime kills the process after reporting | On macOS the TSan runtime terminates the process once it has reported (abort; the VM's crash dump then prints). A suite entry that dies this way shows up as `FAIL_CRASH` with a stderr tail ending in `ThreadSanitizer: reported N warnings` - that tail IS the signal: reproduce the case standalone with the suite's exact env to read the report body, which the harness does not capture. |
| Standalone repro needs the suite env | A workload that crashes in the suite may run clean standalone if you drop the suite env: without `AL_CO_MN=1` there is no sysmon thread, so sysmon-vs-main races vanish. Always copy `AL_GC_MODE=full AL_CO_MN=1 AL_CO_MAXPROCS=1 AL_GC_STATS=1` plus the per-case env from `tests/gc/mem_suite/run.sh`. |
| No line information | The binary carries no debug map and the object files are LTO bitcode, so neither `atos` nor `llvm-objdump` maps a frame address to a source line. A build that keeps debug information in the binary is needed to identify a field. |
| Failure output | The suite runner prints the output of a standard test only through the leak gate summary, so a report is visible only when the test is re-run alone. |

## Race-hunt recipes

- **App boot (import + type() + timers + workers)**: run from a downstream
  checkout, and `rm -rf .alc` first so the cold compile exercises the loader:

  ```
  cd <fa-checkout> && rm -rf .alc
  TSAN_OPTIONS=halt_on_error=0 AL_MODULE_PATH=<atui>/native/lib \
    <alang>/output/bin/al main.al 2> tsan_boot.log
  ```

- **Suite categories**: run `bash tests/run.sh --only coroutine,gc --fresh` on the
  TSan binary. Any race report fails the test, and the report is printed on stderr.
- **Symbolization**: report frames print as `lang::vm::... <null> (al:arm64+0x100497a74)`.
  For the main image the offset is already in vmaddr space, so symbolize with
  `atos -o output/bin/al -l 0x100000000 0x100497a74`.
- **Filtering the report**: the `std::` frames are the interception context. The
  interesting frames are the innermost `lang::` ones on both sides of the race.

## Findings (2026-10-16 session)

1. **FIXED: VM lazy caches raced across M:N workers** (`lang/c/vm/vm.h`,
   `lang/c/vm/core/import.cc`, `lang/c/vm/core/eval.cc`). One worker called `find`
   on `typeNameCache_` (an unordered_map) while another worker's insert rehashed
   it, so the bucket array was freed under the reader (use-after-free). The same
   shape existed in `slotTypeNameCache_`, `CachedMethodName`, and `evalCache_`.
   Fix: one `mutable std::recursive_mutex lazyCacheMutex_` serializes all four.
   The mutex is recursive because `Intern` allocates and a GC round can re-enter
   from `GcNew`.
2. **OPEN: the memdbg forensics ring races with itself** (`lang/c/vm/memdbg.cc`,
   `RecordFree`). The global recent-frees ring is written from the main
   thread and every worker without a lock. TSan reported three write/write races
   on the ring slots and the index. This code is forensics-only (active under
   `AL_MEM_DEBUG`), not interpreter logic. It still matters, because crash
   evidence captured under parallel load can itself be torn. Candidate
   directions: per-thread rings merged at dump time, or atomics or a small mutex
   around the index advance.
3. One FreeAccess boot under TSan SIGSEGV'd (rc=139) right after the first warning
   batch. Treat TSan reports as real defects, not noise.
4. The first boot produced 7 warnings, all pointing at one site (the type-name
   cache). After the fix, the same boot reports only the forensics-ring class.

## Findings (2026-12-13 session)

Build: `bash build.sh -T` with the gate patch applied. Selection:
`bash tests/run.sh --only coroutine,module/hotreload,module,list,set,dict --fresh`.
The run covered the default round, the single-worker round, the
forced-parallel round and the stress-scheduling round.

1. **No report in the reload and container categories.** The list, dict, set,
   module and module/hotreload categories ran without a report in the default
   round. `module/test_module_concurrent_import` reports only when workers
   start eagerly (item 4 below).
2. **Workers still run slices while the main thread finishes `VM::Run`**
   (`test_co_exit_during_churn`, `test_co_mn_exit_with_busy_coro`,
   `test_co_mn_gc_result_waiters`). The main thread writes executor state that
   lives on its own stack while a worker reads it inside `RunCoroSlice` or
   `SyncModuleRootFromAttrs`. The unchanged tree reports the same shapes.
   Tracked as `reviews/issues/issue_477_exit_worker_state_race_20261213.md`.
3. **Concurrent `json.parse` calls race on the global error state of cJSON**
   (`test_co_module_race_family`). Tracked as
   `reviews/issues/issue_478_json_parse_global_error_race_20261213.md`.
4. **A diagnostic check reads the code table length without the import
   mutex** (`test_module_concurrent_import`). `FrameCodeSane` runs only with
   memory debugging on. Tracked as
   `reviews/issues/issue_479_concurrent_import_code_table_race_20261213.md`.
5. **Guard tests that are racy programs under SPEC §14.5.** A coroutine that
   reads a captured loop binding after a park, while the main coroutine
   advances that binding, is an unsynchronized access to shared state.
   `test_co_park_swap_invariant` fell into this shape once module-level block
   bindings became frame slots. It now passes the loop counters as coroutine
   arguments and runs without a report. `test_co_generator_reentry_cancel`
   shares a list between coroutines without synchronization and reports on
   the unchanged tree as well. `test_co_shared_object_race` stores one
   object attribute from two workers by design and reports the same way.
7. **Races on the socket close and wake paths**
   (`test_co_socket_close_dispatch_race`, `test_co_socket_close_wake_race`):
   a wake reads a native park entry that another thread is still
   constructing, the socket timeout callback and a receive call share a
   context field, and close races with receive. The unchanged tree reports
   the same shapes. Tracked as
   `reviews/issues/issue_480_socket_close_wake_races_20261213.md`.
6. **Timing artifacts, not reports.** Under the 5-10x slowdown the three
   cancel window tests (`test_co_cancel_select_window_race`,
   `test_co_cancel_send_window_race`, `test_co_cancel_sleep_window_race`)
   miss their window and fail their assertions on the unchanged tree too.
   The safepoint and churn soak tests exceed their per-test budget inside a
   loaded suite.

## Findings (2026-12-18 session)

Build: gate patch + `PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -T`, then
`bash tests/gc/mem_suite/run.sh` selection.

1. **FIXED: forensic raw-region scan raced with sysmon's global flags**
   (`lang/c/vm/core/gc_roots.cc`, `SweepLiveRawScanEmit`). The full-mode sweep's
   forensics word-reads every readable mapping (thread stacks, module .data,
   malloc heap) while the main thread holds the safepoint barrier. Sysmon is
   NOT part of the barrier and keeps flipping its global atomic bool
   (`g_dumpRequested.exchange` in `SysmonLoop`); the scan's plain 8-byte loads
   overlapped that global and TSan reported one data race - then terminated the
   process, which made 8 mem_suite workloads record `FAIL_CRASH` (rc=139,
   stderr tail `ThreadSanitizer: reported 1 warnings`). The scan only
   pattern-matches words for pointer shapes and never writes, so the reads are
   deliberate; the function already opted out of ASan instrumentation for that
   reason, and the opt-out now covers TSan too
   (`no_sanitize("address", "thread")`). All 8 workloads re-run clean after the
   fix (exit 0, zero reports). Tracked as
   `reviews/issues/issue_516_tsan_mem_suite_sigsegv_20261218.md`.
2. **The harness stderr gap stands**: mem_suite's monitor does not capture the
   child's stderr, so a TSan report body is lost in suite runs; the
   standalone-repro recipe (with the suite env) is the way to read it.

## Open issue linkage

- #137 (macOS-TSan-only wild write) was previously blocked on a Linux x86_64 TSan
  session. This procedure makes the race hunt available on macOS arm64.
  The remaining decision about the `CMakeLists.txt` gate belongs to the owner.
  Until then, apply the local patch per session and keep it uncommitted.
