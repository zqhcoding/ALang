# Agent Reference: Architecture, Syntax, Cross-Platform

This file is split out from AGENTS.md. Read it when the task touches the
internals (compiler, VM, IR, native modules) or platform-specific behavior.
`SPEC_zh.md` remains the authoritative language reference.

## Language Feature Requirements

**Type annotations:**
- `a = 5 : int` (value annotation after)
- `a : int = 5` (type annotation before value)
- `a : int` (type declaration without initialization; the variable must be assigned before use, otherwise using it is a runtime error)
- `function foo() : int` (return type annotation; runtime type checking)

**Nested function scope:**
- Nested functions can access and modify outer scope variables
- Inner functions can access module imports from outer function scope

## Architecture

ALang is a programming language implementation, supporting both interpreted bytecode execution and tensor graph computation.

### Core Components (lang/c/)

**Lexer** (`lang/c/lexer/`): Tokenizes source code. It tracks indentation levels and inserts a phony `}` token when the indent decreases, to close blocks. It reads input from files or strings.

**Parser** (`lang/c/parser/`): Builds the AST from tokens using recursive descent. Handles expressions, statements, functions, graphs, and classes.

**Compiler** (`lang/c/compiler/`): Generates bytecode instructions with symbol pools and constant pools. It uses the visitor pattern to traverse the AST. The implementation is split into module files: types.cc (annotations/inference), stmt_assign.cc, stmt_class.cc, stmt_control.cc, stmt_try_io.cc, module_import.cc, expr_binary.cc, expr_containers.cc, expr_call.cc, expr_name.cc, expr_co.cc and symbols.cc. compiler.cc is the driver (Compile() entry, pass pipeline, handler tables). Shared module statics live in compiler_internal.h. compiler.h holds the Compiler class and the bytecode data model (Inst/InstCall/Constant/Code).

**Bytecode cache** (`lang/c/compiler/cache/`): the `.alc` layer. Each cache header stores the unit's transitive dependency closure as (canonical module id, recorded resolution path, content hash) entries. The closure is assembled at compile time: every module, when its cache is saved or its cached header is loaded, publishes a self-inclusive closure record into `SharedModuleData::moduleClosureEntries`, and an importer merges the records of its direct dependencies — so the chain is transitive by construction and any content change anywhere in the dependency chain fails the importer's validation within the same run. Native and pre-compiled `.alc` dependencies resolve by name at runtime and carry no closure entry. `kCacheVersion` stays at 1 (pre-release owner rule): format evolution never bumps the version and relies on the compiler source fingerprint folded into the build id (the `FP_DIRS` set in `lang/CMakeLists.txt` covers the cache sources) to invalidate all existing caches. Cached modules bake cross-module class layouts transitively, so fingerprint changes must be tested across ALL import resolution shapes — entry-directory-relative, `AL_MODULE_PATH` flat, hierarchical, multi-root with entry-escaped ids, native and pre-compiled dependencies — not just the same-directory shape; `tests/cache/test_cache_consistency.sh` (and its `.ps1` mirror) hold that matrix, including the transitive and unmodified-entry cases.

**VM** (`lang/c/vm/`): A stack-based bytecode interpreter. It executes instructions with call frames for function and graph execution, and includes GraphExecutor for tensor operations. The VM value layer lives in thematic headers: `slot.h` (the NaN-boxed Slot and SlotStack), `exceptions.h` (the exception classes, hierarchy tables, and value rendering), `value_types.h` (the GC payload containers), `coro_types.h` (frames and HeapFrame), and `vm_exec.h` (per-thread exec state and the scheduler). `vm.h` is the umbrella header that holds the VM class. The implementation is split under `vm/core/` by module responsibility: `ops/` (the instruction families load_store, arith_compare, control, attr, call, class_ops, iterator, fused), `builtin/` (the string, bytes, list, dict, and set methods plus the shared key and decode helpers), `sync/` (channel, lock), `coro/` (spawn, slice, drive, generator, park, plus the coro_internal.h seams), `mn/` (the scheduler), and `io/` (stdio, terminal), along with `intrinsics.cc`, `eval.cc`, `import.cc`, `debug_trace.cc`, and `gc_roots.cc`. `vm.cc` remains the lifecycle and entry core. Cross-module helpers live in `core/*/[builtin,coro,io]_internal.h`. NOTE: Release builds require LTO (`CMAKE_INTERPROCEDURAL_OPTIMIZATION` in lang/CMakeLists.txt). The dispatch loops inline their hot handlers, and only the linker can restore those inlinings across the core/ TU boundaries.

**M:N execution forms** (`lang/c/vm/core/mn/scheduler.cc`): `AL_CO_MN` selects the form. `0` is single: one executor, never promotes. `1` or unset is **lazy**, the default: the runtime stays single until the first `co` spawn promotes to the `AL_CO_MAXPROCS` ceiling at a provably quiescent point, and beforehand the spawning thread is the only ALang runner. `2` is eager: the full pool exists at startup. `AL_CO_MAXPROCS` is the pool ceiling in every form. The promotion publishes `totalWorkers_` under the scheduler mutex, so the GC barrier quorum calculation accounts for the higher executor count atomically. The runner scripts (run.sh/run.ps1) cover all three forms in every gated run: the default round is lazy, the single-worker round uses `AL_CO_MN=0`, and the forced-parallel round uses `AL_CO_MN=2`.

**SysMon service thread** (`lang/c/vm/sysmon.cc`): started with every VM. Every 500us it polls the executors to send a targeted SIGURG preemption to overlong coroutine slices (`AL_CO_PREEMPT_MS`), to retake local queues left unprocessed by long native calls (`AL_CO_RETAKE_MS`), and to prompt threads toward GC safepoints. The same thread also carries the hang-abort watchdog (on by default; `AL_VM_WATCHDOG=off` disables it): checks for stale timers, the quiescent blocking pump, and VM-thread heartbeat stalls, at a 500ms real-time cadence. The heartbeat check is skipped while the VM thread is inside the pump; the quiescent-pump check covers that case. Coroutine slices carry no instruction cap in production; the 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`) is the fair-share mechanism. `AL_CO_SCHED_STRESS` shrinks slices to ~12 instructions to amplify races.

**GC safepoint barrier** (`MnEnterSafepointIfRequested` in vm.cc): the quorum is `safepointCount == totalWorkers && poolArrived == poolMembers` - the fixed executor set (main + spawned workers, `totalWorkers`) plus every pool-thread member currently inside ALang execution (`CallFunctionAndReturn`/`RunFunctionToCompletion` on a non-executor thread: such a thread joins at the entry of its outermost call, before any heap operation, and leaves on every exit path). The scheduler exists in every mode, single worker included (`totalWorkers == 1`), so `HandleGcThreshold` always requests the barrier and never collects inline. A collection round may only be run by an executor, because GcMarkRoots walks coordinator-only structures. A pool member that completes the quorum hands off via `quorumReached` instead of collecting. The design follows the Go runtime's stop-the-world (STW) handshake over P tokens. Threads arrive for the barrier at the top of the worker loop, drive, and waitAny (executors), at the nested dispatch loop's 64-instruction cadence (callbacks, first instruction included), in EvalOrExec's loop, and at the JIT back-edge tick (which exits the trace so the enclosing loop can park). GcGuard regions defer arrival (the guard only suppresses collection on the local thread). `tests/ut/safepoint_pool` exercises the whole mechanism; `tests/http/test_http_post_streaming_gc_churn.al` guards the event-loop marshaling design at the ALang level.

### IR/Runtime (lang/ir/, lang/rt/)

**Ops** (`lang/ir/ops/`): Tensor operation definitions (matmul, norm, gelu, softmax, add, etc.) defined through the `ops.list` macro pattern.

**Tensor** (`lang/ir/tensor/`): Tensor representation and data structures for graph mode execution.

**Runtime** (`lang/rt/runtime/`): GraphExecutor builds and executes tensor computation graphs. It includes a kernel library and memory pool management.

### Python Bindings (py/)

**apy module**: Python bindings via pybind11. Provides two decorators:
- `@jit` - JIT compile Python functions as bytecode (function mode)
- `@alg` - Compile as tensor computation graph (graph mode)

Entry point: `py/lang_py/pybind11_api.cc` provides the `DALangPy_` class used by the decorators in `py/python/apy/api.py`.

### Key Patterns

- Macro-based enums: `ops.list`, `instruction.list`, `token_type.list` define enum values via `#define`/`#undef` pattern
- Visitor pattern: `NodeVisitor` base class for AST traversal (used by Compiler)
- Handler tables: VM uses function pointer arrays for instruction dispatch
- String pooling: `StringPool` class interns strings for memory efficiency

### Output Artifacts

- `build/lang/al` - CLI executable for running `.al` source files
- `build/lang/liblang.so` - Shared library with C API
- `build/py/_py.so` - Python bindings module

## Language Syntax

**Language specification:** See `SPEC_zh.md` for complete syntax documentation.

ALang uses `{ }` for code blocks (C-style, not Python-style indent) and `[ ]` for arrays:

```
function fibonacci(n) {
    if n <= 1 { return n }
    return fibonacci(n - 1) + fibonacci(n - 2)
}

graph net(x, y) {
    z = ops.matmul(x, y)
    return ops.add(x, z)
}
```

Key syntax features:
- `{ }` defines code blocks. Whitespace and indentation have no semantic meaning for blocks.
- `<:` operator prints values (output operator)
- `>:input` reads input (input operator)
- `graph` keyword defines tensor computation graphs
- `[ ]` creates arrays - `[42]` is a single-element array, `[]` is empty array
- `()` is used for expression grouping and function calls
- `[ ]` is used for subscript access: `arr[index]`
- Type annotations: `n = 20 : int`, `n : int = 20`, `n : int` (all syntaxes supported)
- Class initializer: `Point(x=5, y=3)` or `Point(5, 3)` - parentheses contain named or positional arguments
- Tensor creation: `tensor([1, 2, 3])` - use `tensor()` function with array argument

## Cross-Platform Support

### Shared Library Extension
The native module loader (`module_loader.cc`) and build script (`build.sh`/`build.ps1`) handle
platform-specific shared library extensions:
- Linux: `.so`
- macOS: `.dylib`
- Windows: `.dll`

### Native Module Loading
`vm.cc` uses platform-specific dynamic loading:
- Linux/macOS: `dlopen`/`dlsym`/`dlclose`
- Windows: `LoadLibrary`/`GetProcAddress`/`FreeLibrary`

### Native Module API Ownership

- **Values that never reach the VM must NOT go through `api->MakeString`/`MakeBytes`.**
  Make* registers the buffer for call-scope sweep; values only handed to the VM
  (return value / `SetAttr` / container element) are transferred there. Internal
  native values (message assembly, paths, error text) use `std::string`.
- **Throw paths bypass the call-end sweep** (C++ unwinding skips it): error
  helpers must free their message buffers before throwing, or assemble the
  message as `std::string` and convert only at the throw boundary.
- Contract details and the three consumption routes are in SPEC §22.6.
- **`lang/api/lang_module.h` is the native module ABI header**: valid C11
  and shared by the VM and every module, which are built from the same
  revision. `LangModuleApi` holds ABI data (`structSize`, `version`), the
  entries every module uses, and one pointer member per domain table
  (`coro`, `loop`, `debug`, `vm`, `object`, `policy`); call state stays
  VM-private and is reached through `Receiver`, `Module` and the domain
  tables. Growth rules: an entry is appended at the end of its table and is
  never inserted, reordered, removed or changed; a new domain table is one
  pointer member appended at the end of `LangModuleApi`; every struct
  crossing the module boundary starts with `structSize` and grows by
  appending fields (the previous layout is kept as a nested first member,
  and a receiver reads an appended field only when `structSize` covers it);
  `LangSlot` keeps its size, and a new value kind is a new type code whose
  payload fits the existing union. Every fallible entry returns
  `LangStatus`; a failure of called ALang code lands in the pending-error
  slot with `LANG_EXCEPTION_PENDING`, and no entry lets a C++ exception cross
  the module boundary. Every header edit updates SPEC §22 in both languages
  in the same commit and migrates every in-tree module, the test native
  modules and `lang/lsp/gen_stubs.cc` together with the header. Document an
  entry's contract in the header next to the entry. The header contracts are
  guarded by the probes in `tests/native_module/` (entry guard, C11 module,
  Import, CallEx, OnShutdown, class bindings).

### macOS Shell Scripts
The `.sh` scripts auto-detect macOS and adapt:
- Compiler: `gcc`/`g++` → `cc`/`c++`
- ASan: `LD_PRELOAD` → `DYLD_INSERT_LIBRARIES`
- RPATH: `patchelf` + `$ORIGIN` → `install_name_tool` + `@loader_path`
- `nproc` → `sysctl -n hw.logicalcpu`
- `timeout` → `gtimeout` (from `brew install coreutils`) or Perl fallback

### Windows PowerShell Scripts
Separate `.ps1` scripts are provided for native Windows builds using MSVC + cmake:
- `build.ps1` — build with MSVC
- `tests/run.ps1` — run test suite
- `benchmark/run.ps1` — ALang only benchmarks
- `tests/native_module/build.ps1` — build native test module with MSVC/MinGW

## Memory Safety Notes

### GC Design Philosophy

Reference counting (RC) is the main reclamation path, and the collectors are opt-in. The mode selector is `AL_GC_MODE=rc|cycle|full`; the literal values are primary, `0/1/2` are aliases, and the default is `rc`:

- **Ref-counting** (`GcRef`/`GcUnref`) frees objects eagerly once their refcount reaches 0, cascading through `UnrefChildSlots` (finalizer, then child unrefs, then slab free). Nearly every object, meaning all acyclic garbage, is freed here without any GC involvement.
- **`rc` (the default)** is pure refcounting. There is no candidate capture and no collector walk; every requested round falls back to the drain-only body. A refcount-positive island is kept until exit; the `AL_GC_STATS` `report`/`preserve`/`strict` settings show it rather than reclaim it (the island report is written to the dump directory, never to stderr).
- **Trial-deletion cycle collector** (`AL_GC_MODE=cycle`, opt-in for production use): candidates are objects whose refcount was decremented without reaching zero (the purple condition). Each round runs barrier-quiesced trial deletion over the candidate subgraph only, so the cost is O(candidates + subgraph). Nothing with rc > 0 is ever freed, so the mark-sweep defenses against premature free have no role. Newborn objects are covered by a protection net (birth pins plus barrier pruning) that catches abandoned half-built temporaries. The embedder teardown is protected by the host-teardown gate (`SetEmbedTeardown` at ~VM entry; the thread-local batches are freed before the slot releases in the exit() window, issue #199). The pre-flip audit of weak holders is complete: the stdout cooperative-write remainder and the extern shadow borrow windows now hold real references, and a cycle round clears snapshot candidate flags before the pin release, so phantom pending units never reach the deferred-release drain.
- **Mark-sweep** (`AL_GC_MODE=full`, the forensic mode) catches everything unreachable, including RC cycles. The sweep frees non-string objects regardless of their refcount. This mode is kept for leak detection and forensics (the mem_suite leak verdicts depend on it); the production path does not depend on it.
- **Data-structure real references**: an Object's listData/dictData/setData carry a real GcRef while attached (`Object::Set*Data`). Detaching defers the pin release to the next safepoint round (`DeferDataChildRelease` -> `DrainPendingDataReleases`), which preserves the borrow-window lifetime the orphan sweep always provided. The liveness filter (`kPendingPinFlag`) lets the drain skip children that the same round's sweep already collected.
- **Newborn protection net (rc and cycle modes)**: every `GcNew` birth carries one collector-owned pin, and the first real reference releases it through a fetch_and ticket. A newborn that is never referenced is retired by the barrier prune (flag plus accounting) but retained until VM teardown: a native handout borrow window carries no refcount edge, so destroying the object there would be unsafe. The retention is bounded (only the exception-mid-construction paths); a late first reference still releases the pin when the entry is erased.
- **Drain-only safepoint rounds**: retired container buffers (SlabAlloc::DeferFree) and data-child pin releases are drained in a dedicated cheap round with no mark and no sweep, so allocator churn never forces a full collection. When the retired volume reaches the 8 MiB pressure point it requests such a round, bypassing the coalescing interval.
- **Round accounting**: every round records the phase timings (roots/mark/sweep/adjust/reap/verify/drain/prune) and the victim classes (rc0 / rc>0 / graced / kept / cycle island) into the memdbg round ring and the `[GCSTATS]`/`[GCROUND]` output. The numbers that decide "is the GC doing RC's job" are measured, not assumed.
- **Integrity walks are opt-in**: the shared-freelist walk (`[SLABCHAIN]`) and the thread-cache walk (`[SLABCACHE]`) run only under `AL_SLAB_VERIFY=2`. When enabled by default they cost gc_pause ~8ms per round, so forensics sessions raise the setting.

### Known Trade-offs (Intentional)

- **Deferred data-child releases**: a detached listData/dictData/setData keeps its parent's pin until the next round drain, so eager RC destroys no longer cascade into the child's entry buffers. Borrow windows over those buffers (eval-stack materializations, module-API handouts) stay valid. The cost: an orphaned child's memory, including its payload, is kept until the next round. The pending volume is capped (`kPendingDataReleaseCap`) because each pending child also raises the incremental live count, which the adaptive threshold scales with.
- **FULL-mode sweep still frees rc>0 objects** (cycles, after the 2-round grace plus the holder-island verdict). The verdict is a leak-safe fallback: if the budget is exhausted or the fan-in cannot be attributed, the object is kept. In cycle mode this machinery does not exist by construction (rc>0 objects are never freed).
- **Embedder signal handlers**: the CLI installs full fatal-signal forensics in main(). Embedders get a minimal opt-in chain via `AL_CRASH_FORENSICS=1` (`InstallEmbeddedForensics`, installed at ~VM start).

### SSL Support

The http module uses libhv with OpenSSL enabled (`WITH_OPENSSL=ON`). HTTPS requests via `http.get`/`http.post` work out of the box (libhv is built with `find_package(OpenSSL REQUIRED)`).

### Unicode Support Status (was: TODO)

- **DONE (issue #9, 2026-09-10): Unicode identifiers.** The lexer accepts
  XID_Start/XID_Continue (Unicode 16.0, strict RFC 3629) non-ASCII identifier
  characters, and the keyword boundary treats XID_Continue characters as part
  of a name (`ifπ` is one identifier). The tables are generated into
  `lang/common/xid_tables.h` / `eaw_tables.h` by
  `lang/common/gen_unicode_tables.al` (run with `output/bin/al`; UCD files
  come from unicode.org and are not committed). The UTF-8 decoder lives in
  `lang/common/utf8.h`, the single source; `gc.h` delegates to it.
- **DONE: Tier-2 caret alignment.** Error carets render by terminal display
  width (East-Asian Wide/Fullwidth = 2 cells) via `DisplayWidthRange` in
  `lang/common/common.h`. The printed `line:col` numbers stay byte-based.
- String literals / f-strings / bytes / comments were always byte-transparent.
- Unicode operators and Unicode digits in numeric literals remain unsupported
  and produce unrecognized-character errors, by design. There are no `\u{}`
  string escapes yet.
- Banner characters use `chr(codepoint)` directly (e.g., `chr(9617)` for `░`).
