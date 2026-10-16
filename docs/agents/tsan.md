# ThreadSanitizer on macOS arm64 (Local TSan Hunt)

How to build and drive TSan on this machine (Apple arm64, Apple clang 21) to
hunt the scheduler/GC race family. The CMake gate still says "Linux x86_64
only" - that is stale for current toolchains; this doc records the working
procedure and the findings. Read together with `docs/agents/co_mn_debugging.md`.

## Status

- Apple clang 21 (`clang-2100.3.34.2`) ships `libclang_rt.tsan_osx_dynamic.dylib`
  for arm64 (check: `dirname $(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib)`).
  The runtime loads and produces actionable reports on Apple Silicon - verified
  empirically on the FreeAccess app boot and suite binaries.
- The `elseif(APPLE)` branch in the root `CMakeLists.txt` still hard-rejects
  TSan (historical: older Apple TSan runtimes were x86_64-only). The patch
  below is intentionally **kept out of the tree** until the owner rules on
  relaxing the gate; apply it manually per session.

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
   which links the TSan runtime. The CommandLineTools system Python refuses it
   ("Sanitizer load violates platform policy") - the same platform policy that
   makes ASan require the Homebrew interpreter. Without `PYTHON_BIN` the build
   reports rc=1 at that step even though `lang` linked fine; when that happens,
   `output/bin/al` is already fresh - check its mtime instead of re-running.

3. Incremental: `bash build.sh -i -T` reuses the TSan cache. Same py-check
   caveat as above.

4. Restore release afterwards: `bash build.sh` (FULL, not `-i` - incremental
   keeps the cached build type and only prints a warning). A TSan binary left
   in `output/bin/al` silently poisons every later timing measurement, suite
   round, and benchmark.

## Pitfalls

| Pitfall | Detail |
|---|---|
| `output/bin/al` overwrite | Single build dir: `-T` replaces the release binary. Suite/bench gates must run on a restored release build. |
| py-check rc=1 | "Sanitizer load violates platform policy" from the system Python - not a compile error; use `PYTHON_BIN` or accept the binary from the failed run after verifying its mtime. |
| Speed | ~5-10x slowdown. Widen `timeout` budgets; expect suite categories to take minutes, not seconds. |
| Report volume | A cold boot of a real app can emit several warnings. Use `TSAN_OPTIONS=halt_on_error=0` to enumerate them all in one run. |

## Race-hunt recipes

- **App boot (import + type() + timers + workers)**: from a downstream
  checkout, `rm -rf .alc` first (cold compile exercises the loader):

  ```
  cd <fa-checkout> && rm -rf .alc
  TSAN_OPTIONS=halt_on_error=0 AL_MODULE_PATH=<atui>/native/lib \
    <alang>/output/bin/al main.al 2> tsan_boot.log
  ```

- **Suite categories**: `bash tests/run.sh --only coroutine,gc --fresh` on the
  TSan binary; any race report fails the test with the report on stderr.
- **Symbolization**: report frames print as `lang::vm::... <null> (al:arm64+0x100497a74)`.
  The offset is already in vmaddr space for the main image - symbolize with
  `atos -o output/bin/al -l 0x100000000 0x100497a74`.
- Filter noise: `std::` frames are the interception context; the interesting
  frames are the innermost `lang::` ones on BOTH sides of the race.

## Findings (2026-10-16 session)

1. **FIXED - VM lazy caches raced across M:N workers** (`lang/c/vm/vm.h`,
   `lang/c/vm/core/import.cc`, `lang/c/vm/core/eval.cc`): `typeNameCache_`
   (unordered_map) hit `find` on one worker while another worker's insert
   rehashed - bucket array freed under the reader (use-after-free). Same
   shape in `slotTypeNameCache_`, `CachedMethodName`, and `evalCache_`.
   Fix: one `mutable std::recursive_mutex lazyCacheMutex_` serializing all
   four (recursive because `Intern` allocates and a GC round can re-enter
   from `GcNew`).
2. **OPEN - memdbg forensics ring races with itself** (`lang/c/vm/memdbg.cc`,
   `RecordFree`): the global recent-frees ring is written from the main
   thread and every worker without a lock (TSan: three write/write races on
   the ring slots + index). Forensics-only (active under `AL_MEM_DEBUG`),
   not interpreter logic - but it means crash evidence captured under
   parallel load can itself be torn. Direction: per-thread rings merged at
   dump time, or atomics/a small mutex around the index advance.
3. A FA boot under TSan SIGSEGV'd (rc=139) right after the first warning
   batch - treat TSan reports as real defects, not noise.
4. The first boot's 7 warnings all pointed at one site (the type-name cache);
   after the fix the same boot reports only the forensics-ring class.

## Open issue linkage

- #137 (macOS-TSan-only wild write, previously gated on a Linux x86_64 TSan
  session): this procedure makes the race hunt available on macOS arm64.
  The `CMakeLists.txt` gate citation is the owner decision to make; until
  then apply the local patch per session and keep it uncommitted.
