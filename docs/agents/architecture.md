# Agent Reference: Architecture, Syntax, Cross-Platform

Split out of AGENTS.md. Read this when the task touches internals (compiler,
VM, IR, native modules) or platform-specific behavior. `A_LANG_SPECIFICATION.md`
remains the authoritative language reference.

## Language Feature Requirements

**Type annotations:**
- `a = 5 : int` (value annotation after)
- `a : int = 5` (type annotation before value)
- `a : int` (type declaration without initialization; must assign before use, otherwise runtime error)
- `function foo() : int` (return type annotation; runtime type checking)

**Nested function scope:**
- Nested functions can access and modify outer scope variables
- Inner functions can access module imports from outer function scope

## Architecture

ALang is a programming language implementation, supporting both interpreted bytecode execution and tensor graph computation.

### Core Components (lang/c/)

**Lexer** (`lang/c/lexer/`): Tokenizes source code. Tracks indentation levels and inserts phony `}` tokens when indent decreases to close blocks. Reads from files or strings.

**Parser** (`lang/c/parser/`): Builds AST from tokens using recursive descent. Handles expressions, statements, functions, graphs, classes.

**Compiler** (`lang/c/compiler/`): Generates bytecode instructions with symbol pools and constant pools. Uses visitor pattern to traverse AST. The implementation is split into module files: types.cc (annotations/inference), stmt_assign.cc, stmt_class.cc, stmt_control.cc, stmt_try_io.cc, module_import.cc, expr_binary.cc, expr_containers.cc, expr_call.cc, expr_name.cc, expr_co.cc and symbols.cc; compiler.cc is the driver (Compile() entry, pass pipeline, handler tables). Shared module statics live in compiler_internal.h. compiler.h keeps the Compiler class + the bytecode data model (Inst/InstCall/Constant/Code).

**VM** (`lang/c/vm/`): Stack-based bytecode interpreter. Executes instructions with call frames for function/graph execution. Includes GraphExecutor for tensor operations. The VM value layer lives in thematic headers (`slot.h` NaN-boxed Slot + SlotStack, `exceptions.h` exception classes + hierarchy tables + value rendering, `value_types.h` GC payload containers, `coro_types.h` frames/HeapFrame, `vm_exec.h` per-thread exec state + scheduler); `vm.h` is the umbrella holding the VM class. The implementation is split under `vm/core/` by module responsibility: `ops/` (instruction families: load_store, arith_compare, control, attr, call, class_ops, iterator, fused), `builtin/` (string/bytes/list/dict/set methods + shared key/decode helpers), `sync/` (channel, lock), `coro/` (spawn, slice, drive, generator, park + coro_internal.h seams), `mn/` (scheduler), `io/` (stdio, terminal), plus `intrinsics.cc`, `eval.cc`, `import.cc`, `debug_trace.cc`, `gc_roots.cc`. `vm.cc` remains the lifecycle/entry core. Cross-module helpers live in `core/*/[builtin,coro,io]_internal.h`. NOTE: Release builds require LTO (`CMAKE_INTERPROCEDURAL_OPTIMIZATION` in lang/CMakeLists.txt) - the dispatch loops inline their hot handlers, which only the linker can restore across the core/ TU boundaries.

**SysMon service thread** (`lang/c/vm/sysmon.cc`): started with every VM; polls executors every 500us for targeted SIGURG preemption of overlong coroutine slices (`AL_CO_PREEMPT_MS`), retake of local queues stranded by long native calls (`AL_CO_RETAKE_MS`), and GC-safepoint nudges. Rides the same thread as the hang-abort watchdog (default on, `AL_VM_WATCHDOG=off` disables): stale-timer, quiescent-blocking-pump, and VM-thread heartbeat-stall checks at a 500ms real-time cadence (the last skipped while the VM thread is pump-resident; the quiescent-pump check covers that shape). Coroutine slices carry no instruction cap in production - the 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`) is the fair-share mechanism; `AL_CO_SCHED_STRESS` shrinks slices to ~12 instructions as a race amplifier.

**GC safepoint barrier** (`MnEnterSafepointIfRequested` in vm.cc): the quorum is `safepointCount == totalWorkers && poolArrived == poolMembers` - the fixed executor set (main + spawned workers, `totalWorkers`) plus every pool-thread member currently inside ALang execution (`CallFunctionAndReturn`/`RunFunctionToCompletion` on a non-executor thread: join at the outermost call's entry before any heap op, leave on every exit path). The scheduler exists in EVERY mode (single worker included - `totalWorkers == 1`), so `HandleGcThreshold` always requests the barrier and never collects inline; a collection round may only be run by an executor (GcMarkRoots walks coordinator-only structures). A pool member that completes the quorum hands off via `quorumReached` instead of collecting. Modeled after the Go runtime's P-token STW handshake. Arrival points: worker loop / drive / waitAny tops (executors), the nested dispatch loop's 64-instruction cadence (callbacks - first instruction included), EvalOrExec's loop, and the JIT back-edge tick (which exits the trace so the enclosing loop can park). GcGuard regions defer arrival (the guard only suppresses the local thread's collection). `tests/ut/safepoint_pool` drives the whole surface; `tests/http/test_http_post_streaming_gc_churn.al` guards the event-loop marshaling design at the ALang level.

### IR/Runtime (lang/ir/, lang/rt/)

**Ops** (`lang/ir/ops/`): Tensor operation definitions (matmul, norm, gelu, softmax, add, etc.) defined via `ops.list` macro pattern.

**Tensor** (`lang/ir/tensor/`): Tensor representation and data structures for graph mode execution.

**Runtime** (`lang/rt/runtime/`): GraphExecutor builds and executes tensor computation graphs. Includes kernel library and memory pool management.

### Python Bindings (py/)

**apy module**: Python bindings via pybind11. Provides two decorators:
- `@jit` - JIT compile Python functions as bytecode (function mode)
- `@alg` - Compile as tensor computation graph (graph mode)

Entry point: `py/lang_py/pybind11_api.cc` provides `DALangPy_` class used by decorators in `py/python/apy/api.py`.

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

**Language specification:** See `A_LANG_SPECIFICATION.md` for complete syntax documentation.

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
- `{ }` defines code blocks - whitespace/indentation has no semantic meaning for blocks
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

The GC uses a hybrid ref-counting + mark-sweep approach:
- **Ref-counting** (`GcRef`/`GcUnref`) eagerly frees objects with refcount=0 (acyclic garbage only)
- **Mark-sweep** (`Collect` → `SweepPhase`) catches all unreachable objects as backup
- The sweep frees non-string objects **regardless of refcount** — refcount only prevents premature RC-free

### Known Trade-offs (Intentional)

- **ClearChildSlots skips child GcUnref**: When `GcUnref` frees an object (refcount=0), `ClearChildSlots` sets child Slot types to `SlotInvalid` without calling `GcUnref` on children. This prevents cascading frees during destructors. Children are freed by the next GC sweep. Intentional to avoid double-free when both RC and sweep paths collide.

### SSL Support

The http module uses libhv with OpenSSL enabled (`WITH_OPENSSL=ON`). HTTPS requests via `http.get`/`http.post` work out of the box (libhv is built with `find_package(OpenSSL REQUIRED)`).

### Unicode Support Status (was: TODO)

- **DONE (issue #9, 2026-09-10): Unicode identifiers.** The lexer accepts
  XID_Start/XID_Continue (Unicode 16.0, strict RFC 3629) non-ASCII identifier
  characters; keyword boundary treats XID_Continue as name chars (`ifπ` is one
  identifier). Tables are generated into `lang/common/xid_tables.h` /
  `eaw_tables.h` by `lang/common/gen_unicode_tables.al` (run with
  `output/bin/al`; UCD files from unicode.org, not committed). The UTF-8
  decoder lives in `lang/common/utf8.h` (single source; `gc.h` delegates).
- **DONE: Tier-2 caret alignment.** Error carets render by terminal display
  width (East-Asian Wide/Fullwidth = 2 cells) via `DisplayWidthRange` in
  `lang/common/common.h`; printed `line:col` numbers stay byte-based.
- String literals / f-strings / bytes / comments were always byte-transparent.
- Unicode OPERATORS and Unicode digits in numeric literals remain unsupported
  (unrecognized-character errors, by design); no `\u{}` string escapes yet.
- Banner chars use `chr(codepoint)` directly (e.g., `chr(9617)` for `░`).
