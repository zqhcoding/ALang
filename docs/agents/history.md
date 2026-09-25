# Agent Reference: Implementation History

Historical changelog of shipped features and fixes, split out of AGENTS.md.
This is a log, not a ruleset -- current behavior is authoritative in
`A_LANG_SPECIFICATION.md`. Do not re-add feature changelogs to AGENTS.md.

## Recent Implementation Updates

### SysMon Scheduler Model (service thread, wall-clock slices)

**Files modified:**
- `lang/c/vm/sysmon.h` / `lang/c/vm/sysmon.cc` (new) - always-on service thread started with every VM; 500us observation pass: targeted SIGURG preemption of slices live past `AL_CO_PREEMPT_MS` (consumed at the interpreter's 64-instruction cadence check / JIT back-edge tick), retake of local queues stranded by long native calls past `AL_CO_RETAKE_MS`, GC-safepoint nudges; the hang-abort watchdog rides the same thread (basic stale-timer mode by default, `AL_VM_WATCHDOG=on` adds the VM-thread heartbeat stall check; `kill -USR2` dump request handler installed for every VM)
- `lang/c/vm/vm.h` / `lang/c/vm/vm.cc` - per-slice observation substrate (`dispatchTick`, `sliceStartUs`, sysmon thread registry); the per-slice instruction cap retired in production (`StressSliceSize()` returns unbounded; the 100-instruction count survives only as the `AL_CO_SCHED_STRESS` micro-slice race amplifier); slice end = 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`) + explicit yield/block + sysmon preemption
- `lang/c/vm/event_loop.h` / `event_loop.cc` - dispatch-lifetime safety for native modules closing sockets/canceling timers from worker threads: watchers/timers mutex-guarded, due timers stage into a `firing` list where `DelTimer` marks cancelled instead of removing, per-thread dispatch guards + `WaitForDispatchIdle` handshake in `UnwatchFd`/`DelTimer`; kqueue fixes (timer ident fall-through into fd dispatch, stale opposite filter on re-watch)
- `A_LANG_SPECIFICATION.md` - 13.3 (scheduling model), 24.3.1 (SysMon + watchdog modes), 24.7 (`AL_CO_PREEMPT_MS`/`AL_CO_RETAKE_MS`); `docs/agents/architecture.md`, `docs/agents/co_mn_debugging.md` updated
- `tests/coroutine/test_co_slice_fairness.al` (new) - compute-bound coros interleave at the wall budget, no starvation; sleep coroutine not delayed by a spinner

**Behavior:** pure-compute coroutines switch at ~2ms granularity instead of every 100 instructions - a full coroutine save/restore per 100 instructions is gone (uniform 10-26% benchmark win on dispatch-bound rows); GC latency is bounded by the sysmon nudge (5ms) now that slices carry no instruction budget; an executor wedged in one long native call no longer strands its queue. Stress mode remains the repro amplifier.

### Unified C++ Logging System

**Files modified:**
- `lang/common/logger.h` / `lang/common/logger.cc` / `lang/common/CMakeLists.txt` - glog-style stream logging core (`LOG_V/D/I/W/E/F`), env-driven config (`AL_LOG_*`), size/daily rotation with age cleanup, async file sink with Error+ synchronous bypass, coroutine id tagging
- 30+ call-site files - `LOG_OUT`/`LOG_ERROR`/`LOG_WARNING` macros and the `ELOOP_DEBUG` printf tracing migrated to stream macros; `lang/c/vm/event_loop_debug.h` deleted
- Build system - `DEBUG_LOG_OUT` cmake switch and `build.sh -d` / `build.ps1 -log` flags removed
- `lang/c/vm/vm.cc` - `SetCoroutineId` hooks in `RunCoroSlice`/`RunCoroUntilDone` (log lines carry a `C<id>` field inside coroutines); hot-path local-variable traces behind cached static Verbose gates
- `tests/ut/log/test_logger.cc` - unit tests (env parsing, filtering, formats, output isolation, rotation, keep-days, multi-thread integrity, async, fatal abort, coro id)

**Behavior:** default `info` level + `stderr` sink keeps normal runs silent;
a disabled log site costs one relaxed atomic load (argument evaluation is
skipped via the glog conditional-expression trick). `FATAL` flushes and
aborts. Module name = parent directory of the source file; per-module
overrides may raise or silence a module via `AL_LOG_MODULES` (the override
gate is a lock-free packed hash table — see below). Multi-DSO safe: the
logger core is compiled once into `liblang`/`lang.dll` and exported via
`LANG_LOG_API` (default visibility on GCC/Clang; dllexport via the dedicated
`logger_dll_obj` on MSVC), so `_py` and other consumers resolve against the
single instance instead of embedding their own. On Windows the gate state is
reached through exported functions (`LangLogGate`/`LangLogOverrideAllows`)
instead of inline data loads — MSVC cannot interpose data symbols and
dllimport would be required on every shared obj TU.

### For-Loop Iterator Evaluate-Once Semantics (fix)

**Files modified:**
- `lang/c/compiler/compiler.h` - Added `forHiddenSeq_` counter member
- `lang/c/compiler/compiler.cc` - `CompileFor` now evaluates a non-Name iterator expression exactly once into hidden local `__for_iter_<seq>_<elem>`; condition (`idx < iter.len`) and element load (`iter[idx]`) use it. Hidden vars renamed to `__for_idx_<seq>_<elem>` / `__for_len_<seq>_<elem>` so nested loops reusing the same element name no longer clobber each other's state
- `tests/control_flow/test_for_over_native_call_mutation.al` (moved from `tests/gc/test_gc_for_over_native_temp.al` — the bug was compiler semantics, not GC; `.env` keeps ALANG_GC_THRESHOLD=1 as GC-churn stress) - Root-cause comment corrected (compiler double-eval, not GC ownership gap); temp dir now platform-aware (TEMP on win32, /tmp elsewhere)
- `tests/control_flow/test_for_iter_eval_once.al` - 11 guards: call/method/subscript/reversed iterators evaluated once, alias-mutation visibility preserved, nested same-name loops, break/continue, throwing iterator, top-level scope

**Root cause:** CompileFor inlined the iterator expression twice per iteration (condition + element load), so side-effecting iterators ran 2N+1 times; `for n : fs.listDir(dir) { fs.remove(...) }` re-listed a shrinking directory each iteration and visited only ~half the entries. The VM operand stack is GC-rooted, so this was never a GC/lifetime issue.

**Supported:**
- `for x : expr` evaluates `expr` exactly once (snapshot semantics like Python/C++/JS)
- Simple Name iterators keep direct name loads (T8 len-hoist path unchanged); T9 range(N) specialization unchanged
- Body mutation of the iterated object through aliases remains visible (.len re-read per iteration)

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
- Tests for unimplemented features kept as "syntax parsing tests"

### Void Type

**Files modified:**
- `lang/c/vm/vm.h` - SlotVoid cases in COMPARE_OP (void==void→true, void!=X→true, ordering→false), SlotEqual (void==void→true), InstJumpTrue/False (void is falsy)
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
- `lang/c/vm/vm.cc` - Run() wrapped in for(;;) { try { dispatch } catch(Exception) { handler search } }
- `lang/c/vm/vm.cc` - Replaced all exit(EXIT_FAILURE) with throw RuntimeError

**Supported:**
- `try { risky() } catch e { handle(e) }` — basic try/catch (no parentheses around variable)
- `try { risky() } catch { cleanup() }` — bare catch (no variable)
- `throw "message"` — throw string value
- `throw 42` — throw any value (int, float, bool, string, object)
- Runtime errors (div by zero, type mismatch, undefined variable, etc.) are now catchable
- Nested try/catch works correctly
- Exception propagates through function calls
- No handler found: prints error with ^~~~ span and exits (preserves previous behavior)

**Additionally supported:**
- `try { } catch e : type { }` — type-specific catch (e.g., `catch e : str { }`)
- Multiple catch blocks with type matching and fallback
- `finally { }` — finally block (with or without catch)
- `throw` — bare re-throw (within catch block, re-throws current exception)
- `try { } catch e : type { } finally { }` — full combination

**Not yet supported:**
- finally-with-return edge case (return in try/finally while exception is active)

### Known Test Failures (26 expected failures)

**Unimplemented features:**
1. **Module circular imports** - `test_circular_chain.al`, `test_import_circular.al`

**Expected failures (tests error handling):**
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
