# Agent Reference: Implementation History

Historical changelog of shipped features and fixes, split out of AGENTS.md.
This is a log, not a ruleset. Current behavior is authoritative in
`SPEC_zh.md`. Do not re-add feature changelogs to AGENTS.md.

## Recent Implementation Updates

### Write-Event Old Value, reload by Path, Concurrent fs.watch, Caught-Exception Call Stacks (breaking)

**Files modified:**
- `lang/c/vm/vm.h`, `core/ops/attr.cc`, `core/builtin/{list,dict,set}_methods.cc`, `core/ops/call.cc`, `module_api.cc` - the write observer's callback is `(container, op, key, value, oldValue)`; dict writes report `add` for a new key and `set` for an existing key regardless of the write form, a set `add` of an existing member raises no event, and the JIT dict-subscript helpers side-exit on an observed container so compiled traces cannot bypass the events
- `lang/c/vm/{exceptions.h,vm_exec.h,vm.cc}`, `core/ops/{control,attr,call}.cc`, `core/eval.cc`, `core/debug_trace.cc`, `core/coro/{slice.cc,drive.cc,generator.cc}`, `core/intrinsics.cc`, `lang/c/compiler/compiler.cc`, `lang/c/vm/intrinsic.h` - every caught exception carries its ALang call chain (`e.stack`, `e.traceback()`, the `traceback(e)` builtin); `dir`/`hasattr`/`getattr` read the exception attribute surface; coroutine and generator fault redelivery carries the faulting body's frames; the chain stores (code index, pc) pairs resolved on read
- `lang/c/vm/core/import.cc`, `core/intrinsics.cc` - `reload` accepts a `.al` source file path (absolute, or relative to the working directory) next to the canonical module name; canonical ids with `/` separators resolve as names again; a bare name that no loaded module carries resolves the way an import of that spelling would (entry file directory, then the module search path), so search-path and `--code` modules reload by their import spelling too; `PreLoadModules` records every source module's path
- `modules/fs/fs_watch.h`, `fs_watch.cc`, `fs_watch_posix.cc`, `fs_watch_win.cc`, `fs_adapter.cc`, `fs_module.cc`, `fs_context.cc` - any number of watches may be active at once, one watcher thread per watch that owns its state; `fs.watch` accepts a list of roots (nested roots deduplicate, one missing path registers nothing), `fs.waitChange` accepts a list of ids; macOS directory events resolve against a snapshot and report only the changed children; the fs shutdown sweep stops every watch
- `lang/api/lang_module.h` (functional ABI addition, see below), `lang/c/vm/capability.cc` - `ListLen`/`ListGet` let native modules read list arguments; the fs.watch gate authorizes every root of the list form
- `modules/fs/fs_adapter.cc` - `fs.listDir` retries `readdir` on `EINTR` like the adjacent `opendir` loop
- `SPEC_zh.md`, `SPEC_en.md` - sections 8.1.7, 8.3.3, 12.4, 15.2, 16.7, new 16.7.1 in SPEC_en
- `tests/list/`, `tests/jit/`, `tests/exception/`, `tests/fs/`, `tests/module/hotreload/`, `tests/SPEC/{8_exceptions,12_set,15_builtin_functions,16_stdlib_modules/7_fs,20_governance}/`, `tests/gc/mem_suite/`, `tests/ut/resume_free/` - guards per rule below

**ABI note:** `lang/api/lang_module.h` gained `ListLen` and `ListGet` (function pointers in the module API struct). This is a functional ABI change the fs.watch list form requires; downstream consumers that hard-copy the header re-copy or byte-compare after picking this up. `LANG_MODULE_API_VERSION` stays at 1.

**Behavior changes and migration:**

1. The write observer's callback receives a fifth argument, the replaced value (void for inserts and structural operations). Callbacks that declare fewer parameters keep working; the trailing arguments are not delivered.
2. A dict write event no longer reports `put` or `merge` as the operation name: every dict write form reports `add` when the key is new and `set` when it replaces an entry. Code that matched `put`/`merge` op names matches `add`/`set` (or checks `oldValue == void`) instead.
3. A set `add` of an element that is already a member raises no event (the set does not change).
4. `reload` accepts a `.al` source file path next to the module name; relative paths resolve against the working directory. Canonical module names that contain `/` resolve as names again (an intermediate commit misread every name with a separator as a path).
5. The one-watch-per-process limit is gone: `fs.watch` registers any number of watches, and a second `fs.watch` no longer raises `OSError`. `fs.watch` accepts a list of roots; `fs.waitChange` accepts a list of ids.
6. On macOS a directory structural change no longer reports the directory plus every direct child; only the changed children are reported (the directory path itself when the snapshot comparison finds no difference). A naive reload loop no longer reloads every sibling module for one save.
7. A caught exception exposes `e.stack` (a list of `{codeName, filename, lineno}` dicts, innermost first, at most 32 frames) and `e.traceback()`; the `traceback(e)` builtin renders the same chain for raw thrown values, whose chain is recorded on the catching coroutine and resolves there at any later point (the same literal text is one object; ints/floats/bools match by value; the next raw-value catch in that coroutine replaces the record). `dir(e)`/`hasattr(e, name)`/`getattr(e, name[, default])` read the exception attributes instead of returning nothing.
8. `fs.listDir` no longer fails with `OSError` when a signal interrupts a large directory read; the read is retried.

### Block Scope, Bare-Name Declaration, and Stripped Input (breaking)

**Files modified:**
- `lang/c/compiler/stmt_control.cc`, `stmt_try_io.cc`, `stmt_assign.cc`, `expr_name.cc`, `symbols.cc` - every brace-delimited body is a block scope; a name on a line by itself is a declaration; the compiler rejects a read of a pre-declared name that is not assigned on every path
- `lang/c/compiler/instruction.list`, `lang/c/vm/core/ops/control.cc`, `load_store.cc`, `lang/c/jit/jit_runtime.cc` - `Inst_ResetSlot` clears a block-scoped slot when its block ends; closure captures bind to slots at compile time
- `SPEC_zh.md`, `SPEC_en.md` - sections 3.4, 3.4.1, 5.2.2, 15.2, 23.2
- `tests/control_flow/`, `tests/functions/`, `tests/SPEC/3_variables/4_scope/` - guards for each rule below

**Breaking changes and migration:**

1. A name first assigned inside a block (an `if`/`while`/`for`/`try` body, or a bare `{}` block) is a new binding of that block and disappears when the block ends. When the value must outlive the block, declare the name in the enclosing scope first by writing the name on a line by itself.
2. The `try` body, each `catch` body, and the `finally` body are separate scopes. The catch variable is a new binding for each catch clause.
3. The `for-in` element variable is a new binding on every iteration and disappears when the loop ends. A closure created inside an iteration captures the binding of that iteration.
4. A name on a line by itself is a declaration: it creates the binding in the innermost block when no binding is visible, and it does nothing when a binding already exists. Reading such a name before it is assigned on every path is a compile error. Replace an `x = void` line used to prepare a conditional assignment with a bare-name declaration.
5. `input()` always returns `str` and no longer infers a type. Convert explicitly where a number is needed, for example `int(input())`.
6. `readLine()` returns the line without its line terminator. Append `"\n"` where the terminator was relied upon.
7. The `static` and `inline` modifiers are compile errors. Remove them.
8. Indentation no longer defines a block. Add braces around bodies that relied on indentation.

### SysMon Scheduler Model (service thread, wall-clock slices)

**Files modified:**
- `lang/c/vm/sysmon.h` / `lang/c/vm/sysmon.cc` (new): an always-on service thread started with every VM. It runs a 500us observation pass that does three things: it preempts slices still running past `AL_CO_PREEMPT_MS` with a targeted SIGURG (the deadline is consumed at the interpreter's 64-instruction cadence check and at JIT back-edge ticks), it retakes local run queues that a long native call past `AL_CO_RETAKE_MS` has left stranded, and it nudges GC safepoints. The hang-abort watchdog runs on the same thread. By default it uses stale-timer detection, and `AL_VM_WATCHDOG=on` adds the VM-thread heartbeat stall check. The `kill -USR2` dump request handler is installed for every VM.
- `lang/c/vm/vm.h` / `lang/c/vm/vm.cc`: added the per-slice observation support data (`dispatchTick`, `sliceStartUs`, and the sysmon thread registry). The per-slice instruction cap was retired from production: `StressSliceSize()` now returns an unbounded value, and the 100-instruction count survives only as the micro-slice race amplifier under `AL_CO_SCHED_STRESS`. A slice ends when its 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`) is spent, on an explicit yield or block, or when sysmon preempts it.
- `lang/c/vm/event_loop.h` / `event_loop.cc`: made it safe for native modules to close sockets or cancel timers from worker threads while a dispatch is in flight. Watchers and timers are mutex-guarded. Due timers are staged into a `firing` list, where `DelTimer` marks a timer cancelled instead of removing it. `UnwatchFd` and `DelTimer` take per-thread dispatch guards and finish with the `WaitForDispatchIdle` handshake. kqueue fixes: a timer ident no longer falls through into fd dispatch, and re-watching clears the stale opposite filter.
- `SPEC_zh.md` - sections 13.3 (scheduling model), 24.3.1 (SysMon and watchdog modes) and 24.7 (`AL_CO_PREEMPT_MS`/`AL_CO_RETAKE_MS`) updated; `docs/agents/architecture.md` and `docs/agents/co_mn_debugging.md` updated.
- `tests/coroutine/test_co_slice_fairness.al` (new): compute-bound coroutines interleave at the wall-clock budget with no starvation, and a sleeping coroutine is not delayed by a spinning one.

**Behavior:** pure-compute coroutines now switch at ~2ms granularity instead of every 100 instructions. The full coroutine save/restore that ran every 100 instructions is gone, which won 10-26% uniformly on dispatch-bound benchmark rows. GC latency is bounded by the sysmon nudge (5ms) now that slices carry no instruction budget. An executor wedged in one long native call no longer strands its queue. Stress mode remains the amplifier for reproducing scheduling races.

### Unified C++ Logging System

**Files modified:**
- `lang/common/logger.h` / `lang/common/logger.cc` / `lang/common/CMakeLists.txt`: the glog-style stream logging core (`LOG_V/D/I/W/E/F`). Configuration comes from the environment (`AL_LOG_*` variables). Rotation supports size and daily modes with age cleanup, the async file sink writes Error and above synchronously past the queue, and log lines carry a coroutine id.
- 30+ call-site files: the `LOG_OUT`/`LOG_ERROR`/`LOG_WARNING` macros and the `ELOOP_DEBUG` printf tracing were migrated to the stream macros. `lang/c/vm/event_loop_debug.h` was deleted.
- Build system: the `DEBUG_LOG_OUT` cmake switch and the `build.sh -d` / `build.ps1 -log` flags were removed.
- `lang/c/vm/vm.cc`: `SetCoroutineId` hooks in `RunCoroSlice` and `RunCoroUntilDone`, so log lines carry a `C<id>` field inside coroutines. Local-variable traces on hot paths sit behind cached static Verbose gates.
- `tests/ut/log/test_logger.cc`: unit tests for env parsing, filtering, formats, output isolation, rotation, keep-days, multi-thread integrity, async writing, fatal abort, and the coroutine id.

**Behavior:** the default `info` level with the `stderr` sink keeps normal runs silent;
a disabled log site costs one relaxed atomic load (argument evaluation is
skipped via the glog conditional-expression idiom). `FATAL` flushes and
aborts. The module name is the parent directory of the source file, and
per-module overrides via `AL_LOG_MODULES` can raise or silence a module (the override
gate is a lock-free packed hash table, see below). The design is safe across multiple
DSOs: the logger core is compiled once into `liblang`/`lang.dll` and exported via
`LANG_LOG_API` (default visibility on GCC/Clang; dllexport via the dedicated
`logger_dll_obj` on MSVC), so `_py` and other consumers resolve against the
single instance instead of embedding their own. On Windows the gate state is
reached through exported functions (`LangLogGate`/`LangLogOverrideAllows`)
instead of inline data loads. MSVC cannot interpose data symbols, and
dllimport would be required on every shared-object translation unit.

### For-Loop Iterator Evaluate-Once Semantics (fix)

**Files modified:**
- `lang/c/compiler/compiler.h` - Added `forHiddenSeq_` counter member
- `lang/c/compiler/compiler.cc` - `CompileFor` now evaluates a non-Name iterator expression exactly once into hidden local `__for_iter_<seq>_<elem>`; condition (`idx < iter.len`) and element load (`iter[idx]`) use it. Hidden vars renamed to `__for_idx_<seq>_<elem>` / `__for_len_<seq>_<elem>` so nested loops reusing the same element name no longer clobber each other's state
- `tests/control_flow/test_for_over_native_call_mutation.al` (moved from `tests/gc/test_gc_for_over_native_temp.al`; the bug was compiler semantics, not GC; the `.env` keeps ALANG_GC_THRESHOLD=1 as GC-churn stress) - the root-cause comment was corrected (double evaluation by the compiler, not a GC ownership gap), and the temp directory is now chosen per platform (TEMP on win32, /tmp elsewhere)
- `tests/control_flow/test_for_iter_eval_once.al` - 11 guards: call, method, subscript, and reversed iterators are evaluated once; alias-mutation visibility is preserved; nested same-name loops, break/continue, a throwing iterator, and top-level scope are covered

**Root cause:** CompileFor inlined the iterator expression twice per iteration (condition and element load), so side-effecting iterators ran 2N+1 times. For example, `for n : fs.listDir(dir) { fs.remove(...) }` re-listed a shrinking directory on each iteration and visited only ~half the entries. The VM operand stack is GC-rooted, so this was never a GC/lifetime issue.

**Supported:**
- `for x : expr` evaluates `expr` exactly once (snapshot semantics like Python/C++/JS)
- Simple Name iterators keep direct name loads (the T8 len-hoist path is unchanged); the T9 range(N) specialization is unchanged
- Body mutation of the iterated object through aliases remains visible (.len is re-read per iteration)

### Uninitialized Variable Type Declaration

**Files modified:**
- `lang/c/parser/stmt.list` - Added `StmtType_TypeDecl`
- `lang/c/parser/ast_node.h` - Added `TypeDecl` struct
- `lang/c/parser/parser.cc` - Added `ParseTypeDecl()` for `a : int` syntax
- `lang/c/compiler/instruction.list` - Added `Inst_DeclareVar`
- `lang/c/compiler/compiler.cc` - Implemented `CompileTypeDecl`
- `lang/c/vm/vm.cc` - Added `InstDeclareVar` and runtime check for uninitialized variables

**Supported:**
- `a : int` - type declaration without initialization
- Runtime error if variable used before assignment
- Error messages now include correct line numbers

### Function Return Type Annotation

**Files modified:**
- `lang/c/parser/ast_node.h` - Added `returnType` field to Function struct
- `lang/c/parser/stmt.h` - Updated `MakeFunctionStmt` with returnType parameter
- `lang/c/parser/parser.cc` - Parse return type annotation in `ParseFunctionDef`
- `lang/c/compiler/compiler.h` - Added `returnType` field to Code struct
- `lang/c/compiler/compiler.cc` - Compile return type from AST to Code
- `lang/c/vm/vm.h` - Added `GetSlotTypeFromName` helper function
- `lang/c/vm/vm.cc` - Return type checking in `InstReturnVal`

**Supported:**
- `function foo() : int { return 42 }` - Return type annotation
- Runtime type mismatch error if return value doesn't match declared type
- Non-void function must return value (error if missing return statement)
- Supported types: int, float, bool, string, void

### CompileMessage Line Number Fix

**Files modified:**
- `lang/c/vm/vm.h` - Added `GetCurrentLineno()` helper
- `lang/c/vm/vm.cc` - All error messages now include proper line numbers

### Modulo Operator (%)

**Files modified:**
- `lang/c/compiler/instruction.list` - Added `BinaryMod` instruction
- `lang/c/compiler/compiler.cc` - Added modulo handling in `CompileBinary` and `CompileAugAssign`
- `lang/c/vm/vm.h` - Added `InstBinaryMod` declaration
- `lang/c/vm/vm.cc` - Implemented `InstBinaryMod` with support for:
  - Integer modulo: `10 % 3 = 1`
  - Float modulo using `std::fmod`
  - Mixed int/float modulo

**Removed unsupported test:**
- `tests/control_flow/test_do_while.al` (do_while not planned)

### Break/Continue Implementation

**Files modified:**
- `lang/c/compiler/compiler.cc` - Implemented break/continue jump tracking and patching
- Added `pendingBreakJumps_` and `pendingContinueJumps_` vectors for loop control

**Supported:**
- `break` in while and for loops
- `continue` in while and for loops
- Nested loop break/continue handling

### For Loop Bytecode Compilation

**Files modified:**
- `lang/c/compiler/compiler.cc` - Implemented `CompileFor` with:
  - Hidden index variable `__for_idx_<elemName>`
  - Element loading via `LoadSubscript`
  - Increment and loop back jump

**Supported:**
- `for element : array { body }` iteration
- Array element access in loop body

### Array Subscript (0-based indexing)

**Files modified:**
- `lang/c/vm/vm.cc` - Fixed `InstLoadSubscript` to use 0-based indexing

### Test Organization

- Organized tests/ by syntax feature (basic, operators, control_flow, functions, array, string, class, module, io, exception, graph, error, integration)
- 91 test files created covering all syntax features
- Tests for unimplemented features were kept as "syntax parsing tests"

### Void Type

**Files modified:**
- `lang/c/vm/vm.h` - added SlotVoid cases: in COMPARE_OP (void==void is true, void!=X is true, ordering comparisons are false), in SlotEqual (void==void is true), and in InstJumpTrue/False (void is falsy)
- `lang/c/lexer/keyword.list` - Added `KEYWORD(void)` generating `KwId_void`
- `lang/c/lexer/literal_type.list` - Added `TYPE(void)` generating `ConstType_void`
- `lang/c/parser/expr.h` - Added `MatchKeywordVoid()` for void keyword parsing
- `lang/c/parser/parser.cc` - Handle `void` keyword in `ParseIdentifier()`
- `lang/c/compiler/compiler.cc` - `CompileName()` emits `LoadConst` with `ConstType_void` for "void"
- `lang/c/compiler/compiler.cc` - Added `ConstType_void` to `FindConstantIndex`
- `lang/c/compiler/compiler.cc` - Added void symbol to `InitIntrinsicSymbols`
- `lang/c/vm/vm.cc` - Added `ConstType_void` cases in `ConvertConstType`, `InstLoadConst`
- `lang/c/vm/vm.cc` - `InstLoadIntrin`/`InstCallIntrin` void intrinsic
- `lang/c/vm/vm.cc` - Void is falsy in conditionals, void annotation means "no type constraint"

**Supported:**
- `void == void` → true, `void != void` → false
- `void != X` → true (any non-void), `void == X` → false
- Ordering (`void > X`, `void < X`) → false
- `not void` → true (void is falsy)
- `x = void` — void literal assignment
- `<: void` prints "void"
- `: void` annotation means no type constraint (like `any`)
- `assert(void)` gives specific error message

### Exception Handling

**Files modified:**
- `lang/c/vm/vm.h` - Exception base class, RuntimeError subclass, ExceptionHandler struct
- `lang/c/vm/vm.h` - Replaced exit(EXIT_FAILURE) with throw RuntimeError in BINARY_OP, UNARY_MINUS_OP, UNARY_NOT_OP macros
- `lang/c/compiler/instruction.list` - Added Inst_TryEnter, Inst_TryExit, Inst_Throw
- `lang/c/lexer/keyword.list` - Added KEYWORD(void) and KEYWORD(finally)
- `lang/c/parser/stmt.list` - Added STMT(Try), STMT(Throw)
- `lang/c/parser/ast_node.h` - Added Try and Throw union fields
- `lang/c/parser/ast_node.cc` - Added ToString and memory cleanup for Try/Throw
- `lang/c/parser/stmt.h` - Added TryPattern, ThrowPattern, factory functions
- `lang/c/parser/expr.h` - Added MatchKeywordVoid()
- `lang/c/parser/parser.cc` - Added ParseTry(), ParseThrow()
- `lang/c/compiler/compiler.cc` - Implemented CompileTry(), CompileThrow()
- `lang/c/vm/vm.cc` - InstTryEnter, InstTryExit, InstThrow handlers
- `lang/c/vm/vm.cc` - wrapped the main dispatch loop: Run() now runs for(;;) { try { dispatch } catch(Exception) { handler search } }
- `lang/c/vm/vm.cc` - Replaced all exit(EXIT_FAILURE) with throw RuntimeError

**Supported:**
- `try { risky() } catch e { handle(e) }` — basic try/catch (no parentheses around variable)
- `try { risky() } catch { cleanup() }` — bare catch (no variable)
- `throw "message"` — throw string value
- `throw 42` — throw any value (int, float, bool, string, object)
- Runtime errors (div by zero, type mismatch, undefined variable, etc.) are now catchable
- Nested try/catch works correctly
- Exception propagates through function calls
- No handler found: the error prints with the ^~~~ span and the VM exits (this preserves the previous behavior)

**Additionally supported:**
- `try { } catch e : type { }` — type-specific catch (e.g., `catch e : str { }`)
- Multiple catch blocks with type matching and fallback
- `finally { }` — finally block (with or without catch)
- `throw` — bare re-throw (within catch block, re-throws current exception)
- `try { } catch e : type { } finally { }` — full combination

**Not yet supported:**
- The finally-with-return edge case: returning from try/finally while an exception is active

### Known Test Failures (26 expected failures)

**Unimplemented features:**
1. **Module circular imports** - `test_circular_chain.al`, `test_import_circular.al`

**Expected failures (error-handling tests):**
- Error tests verify that runtime errors produce correct output with ^~~~ spans
- All error/ category tests are negative tests that intentionally trigger runtime errors

### type() Built-in Function

**Files modified:**
- `lang/c/vm/vm.h` - Added `SlotTypeType` to SlotType enum, handled in `GetSlotTypeStr`, `GetSlotStr`, `GetSlotStrLen`, `AppendSlotStr`, `SlotHash`, `SlotEqual`, `COMPARE_OP`, `InstJumpTrue`/`InstJumpFalse`
- `lang/c/vm/vm.cc` - Implemented `type()` in `InstCallIntrin` (returns SlotTypeType with interned type-name string), `.name` attribute in `InstLoadAttr`
- `lang/c/vm/intrinsic.h` - Added `IntrinsicType_type` enum value
- `lang/c/compiler/compiler.cc` - Added `"type"` to `InitIntrinsicSymbols`

**Supported:**
- `type(x)` returns a type descriptor (`SlotTypeType`) — not a string
- `type(x) == type(y)` — type equality comparison
- `t.name` — returns type name string (e.g., "int", "float", "str", "bool", "list", "dict", "set", "void", "tensor", "class")
- Container type discrimination: list, set, dict are distinguished by checking `arrayData`/`setData`/`dictData` pointers on Object

### Parameterized Type Annotations (`list[T]`, `list[*]`, `dict[K,V]`)

**Files modified:**
- `lang/c/parser/expr.list` - Added `EXPR(TypeAnnotated)`, `EXPR(Wildcard)`
- `lang/c/parser/ast_node.h` - Added `TypeAnnotated` (baseType, params[], paramsLen) and `Wildcard` structs
- `lang/c/parser/ast_node.cc` - Cleanup and ToString for new expression types
- `lang/c/parser/expr.h` - Added `MakeTypeAnnotatedExpr()`, `MakeWildcardExpr()` factory functions
- `lang/c/parser/ast_visitor.h` - Visitor cases for new types
- `lang/c/parser/parser.h` - Added `ParseTypeExpr()` declaration
- `lang/c/parser/parser.cc` - Implemented `ParseTypeExpr()` for type expressions; updated `ParseTypeAnnotation()`, `ParseTypeDecl()`, `ParseFunctionDef()` to use it

**Supported syntax:**
- `a : list[str]` — simple parameterized type
- `a : list[*]` — wildcard element type (accepts any)
- `a : list[bool, str, int]` — multiple type params
- `a : list[dict]` — nested types (dict as list element type; nested `list[list[str]]` also works)
- `a : list = [1,2,3]` — bare `list` annotation (no param checking)
- `function foo() : list[str]` — function return type (stores base type only)
- `a : dict = {"k": 1}` — dict annotation

### Compile-Time Type Inference and Validation

**Files modified:**
- `lang/c/compiler/compiler.h` - Added `TypeAnnotation` struct (baseType, paramTypes[], wildcard), `InferredType::matches()`, `Compiler::InferTypeFromExpr()`, `Compiler::ValidateTypeAnnotation()`, `varAnnotations` vector on Code struct
- `lang/c/compiler/compiler.cc` - Implementation of type inference and validation

**Inferred types from expressions:**
- Literals: `5` → int, `3.14` → float, `true` → bool, `"hi"` → str
- Lists: `[1, 2, 3]` → `list[int]`, `[1, "a"]` → `list[*]` (mixed types → wildcard)
- Dicts: `{"k": 1}` → `dict`
- Sets: `{1, 2, 3}` → `set`
- Variable references: look up declared type from annotation

**Validation rules:**
- `x : int = 5` → OK
- `x : int = "hello"` → COMPILE ERROR: `expected 'int' but inferred 'str'`
- `x : list[str] = [1, 2, 3]` → COMPILE ERROR: `expected 'list[str]' but inferred 'list[int, int, int]'`
- `x : list[*] = [1, "hello"]` → OK (wildcard accepts any)
- `x : void = 5` → OK (void annotation accepts any type — no constraint)
- Unannotated assignments (`x = 5`) → no validation
- `a = 5 : int` (post-value annotation) → validated same as prefix
- Unknown/inferrable expressions (function calls, binary ops, etc.) → skip validation
