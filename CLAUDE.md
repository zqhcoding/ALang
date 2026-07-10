# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build Commands

Build the project:
```bash
bash build.sh                 # Full build (release mode)
bash build.sh -D              # Debug build
bash build.sh -i              # Incremental build (reuse existing build dir)
bash build.sh -d lexer,parser # Enable debug logging for specific modules
bash build.sh -r              # Enable RUN_TENSOR feature
```

Run the compiled executable:
```bash
./build/lang/alang lang/sample/fibonacci_20.al
./build/lang/alang lang/sample/llm_sample.al
```

Run Python tests:
```bash
PYTHONPATH=build/py:py/python python py/python/check_api.py
```

## Code Style

- Use clang-format with the project's `.clang-format` configuration (Google-based, 2-space indent, 120 column limit)
- Format C++ code before committing: `clang-format -i <file>`
- Do not sort includes (`SortIncludes: false` in .clang-format)
- **ALL comments must be in English only** - Never use Chinese or other non-English text in code comments
- Before committing, verify no non-ASCII characters in comments: `git diff --cached | grep "^+" | grep -P '[^\x00-\x7F]'`
- **All control flow statements (`if`/`else`/`while`/`for`/`elif`) must use braces `{}` even for single-line bodies. Never write `if (cond) stmt;` or `if (cond)\n    stmt;` without braces.**
- **Never suppress unused-result warnings with `(void)` cast** — always properly handle the return value (check for errors, close resources, report appropriately).
## Naming Conventions

### C++ Code (lang/c/, modules/, lang/ir/, lang/rt/, py/)

- **PascalCase** for: type names, struct names, function definitions, enum values (e.g., `LangSlot`, `LangModuleApi`, `NetHvAddTimer`, `SlotBool`)
- **camelCase** for: local variables, function parameters, struct member variables (e.g., `delayMs`, `peerHost`, `ctxPtr`, `argCount`)
- **camelCase_** (trailing underscore) for: class member variables (e.g., `readyQueue_`, `blockingPumpFunc_`)
- **camelCase** for: getter/setter methods (no trailing underscore on methods)
- **Macro constants**: UPPER_SNAKE_CASE (e.g., `LANG_SLOT_BOOL`, `LANG_MODULE_API_VERSION`)
- **C standard library types/functions**: preserve original naming (e.g., `sockaddr_in`, `getaddrinfo`, `hevent_userdata`)
- Avoid `alang_` prefix; use `Lang` prefix for public API types (e.g., `LangSlot`, not `alang_slot_t`)
- NO snake_case for identifiers (except macros and C stdlib names)

### A-Lang Source Code (*.al files — the language itself)

- **PascalCase** for: function definitions and calls (e.g., `ParseAction`, `AgentTurn`, `WebSearch`, `TestLenProperty`)
- **camelCase** for: local variables, parameters, class attributes (e.g., `actionPos`, `emptyCount`, `baseVal`)
- **PascalCase** for: class method definitions (e.g., `SetName`, `IsAlive`, `TakeDamage`)
- **camelCase** for: built-in type methods (e.g., `.append()`, `.toString()`, `.startsWith()` — these are lowercase-starting because they're methods on built-in types, not user-defined functions)
- **snake_case NOT allowed** for user-defined identifiers — use PascalCase/camelCase instead
- **File and directory names**: snake_case is allowed (e.g., `test_array_methods.al`, `repl_utils/`, `lama)
- String literals are NOT affected by naming conventions — preserve their original content

### Built-in Method / Intrinsic Names (user-facing API)

- **camelCase** for built-in type methods (e.g., `.toString()`, `.startsWith()`, `.rFind()`, `.toList()`)
- **camelCase** for module function names (e.g., `socket.tcpConnect`, `http.get`, `fs.readFile`, `time.timeNs`, `os.getEnv`)
- **PascalCase** for intrinsic/global functions (e.g., `readLine`, `type`, `range`)
- snake_case names must be **rejected with explicit errors** directing users to the correct form (e.g., `'to_string' is incorrect, use 'toString'`). When adding new built-in methods or intrinsics, also add error checks for common snake_case misspellings.

## Git Commit Rules

**CRITICAL: Only commit files that you actually modified.**

- Never commit unrelated files (CLAUDE.md, README, etc.) unless specifically asked
- Always check `git status` before committing to verify ONLY your modified files are staged — never blindly stage all changes from other developers or untracked files
- Use `git add <specific-files>` instead of `git add -A` / `git add .` for precise control
- Review staged changes with `git diff --cached` before committing
- **Each subtask completion requires its own git commit** — do NOT batch multiple subtasks into one commit. Finish one, commit it, then move to the next.
- Commit after verifying the fix works, before moving to the next subtask
- **NEVER use git push** — Do not push to remote repository unless explicitly asked by the user

## Crash Handling Rules

When encountering crashes, segfaults, heap corruptions, or other serious runtime bugs:

1. **Record as a TODO subtask immediately** — before proceeding with the primary task, create a todo item describing the crash.

2. **Complete the current primary task first** — continue working on whatever feature/fix was originally requested.

3. **After the primary task is complete, investigate and fix each recorded crash** — do not leave crashes unaddressed.

4. **Investigation workflow for memory bugs:**
   - If the crash reproduces with AddressSanitizer (`-fsanitize=address -g -O1`), use the ASAN stack trace to find the exact write that overflows.
   - If the crash is optimizer-dependent (only at `-O3`), try `-O2` with ASAN, then `valgrind`.
   - If the crash path is path-dependent, the bug is likely a use-after-free or buffer overflow exposed by heap layout — test with different file paths and input sizes.
   - Always verify a fix by running both the crashing command and the full test suite.

## Development Workflow Rules

**Pre-work (before first subtask each session):**
1. Run `bash tests/run.sh` to record baseline test pass rate — ensures new changes don't break existing functionality
2. Run `bash benchmark/run.sh` (twice, take best A-Lang(ms) value) to record baseline performance — ensures no performance regression from new features

**Subtask completion workflow:**
1. Complete subtask implementation/analysis (add corresponding test cases for new features)
2. Verify all works AND run full tests to confirm pass rate and benchmark is consistent (no regressions against baseline)
3. Review your changes: is the code reasonable? any redundant or dead code to clean up?
4. `git commit` (only your modified files)
5. Move to next subtask

**.alc cache rule:** When modifying compiler or VM code paths (compiler.cc, vm.cc, instruction.list, etc.), always delete `.alc` cache files before reproducing bugs: `find . -name "*.alc" -type f -delete`. Stale `.alc` files cache compiled bytecode and will mask changes to compilation behavior.

**Code modification rules (IMPORTANT):**
- For speculative/guess-based code changes: if verification shows no effect, REVERT the change immediately
- Do NOT leave unverified guess-based changes in the codebase
- All changes must have clear rationale and evidence — never modify code without a justified reason
- After verification passes, always re-review the diff: eliminate redundant code, dead code, or unnecessary changes

**Build optimization:**
- For routine code changes (non-structural, e.g., fixing bugs, adding features, refactoring), use `bash build.sh -i` (incremental build) to reuse the existing build directory and save time. Only use full `bash build.sh` when the build system itself changes (e.g., CMakeLists.txt, new source files requiring cmake re-configuration, dependency changes).

**Test failure handling:**
- Fix the implementation (lexer/parser/compiler/VM), NOT the test case
- Never modify test cases to avoid failures — tests serve as guardians; keep them intact
- If a feature is unsupported, add it to the TODO list instead of deleting the test
- Tests for unimplemented features remain as "syntax parsing tests" to validate parser behavior

## Test Development Guidelines

**Tests verify language features - fix the implementation, not the tests.**

- If a test fails, fix the language implementation (lexer/parser/compiler/VM), not simplify the test
- Only delete tests for features that are explicitly NOT supported (e.g., do_while was confirmed unsupported)
- Tests for unimplemented features should remain as "syntax parsing tests" to validate the parser
- Run tests with timeout to prevent infinite loops: `timeout 120 bash tests/run.sh`
- Run benchmarks: `bash benchmark/run.sh`
- **All test cases must use `assert()` to validate results** — NEVER rely on printing `FAIL`/`PASS` messages alone. Every `FAIL` print path must be accompanied by `assert(false)` (or equivalent) to terminate with non-zero exit code. Any new test that only prints `FAIL` without asserting will be rejected.

## SPEC Test Maintenance

The `tests/SPEC/` directory mirrors `A_LANG_SPECIFICATION.md` with validation tests for every testable section.

**Rules:**
1. When `A_LANG_SPECIFICATION.md` is updated (any section modified/added/removed), the corresponding SPEC tests MUST be updated in sync
2. SPEC tests use `assert()` to validate spec claims; error cases match what the spec describes
3. If implementation disagrees with spec: write test as the spec describes, add `# TODO: mismatch — spec says X but impl does Y` in the test file
4. Non-testable sections (pure reference tables, version info, etc.) can be skipped
5. Each `####` spec heading gets its own subdirectory under `tests/SPEC/<chapter>_<name>/<section>_<name>/<subsection>_<name>/` with a thin validation test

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

A-Lang is a programming language implementation, supporting both interpreted bytecode execution and tensor graph computation.

### Core Components (lang/c/)

**Lexer** (`lang/c/lexer/`): Tokenizes source code. Tracks indentation levels and inserts phony `}` tokens when indent decreases to close blocks. Reads from files or strings.

**Parser** (`lang/c/parser/`): Builds AST from tokens using recursive descent. Handles expressions, statements, functions, graphs, classes.

**Compiler** (`lang/c/compiler/`): Generates bytecode instructions with symbol pools and constant pools. Uses visitor pattern to traverse AST.

**VM** (`lang/c/vm/`): Stack-based bytecode interpreter. Executes instructions with call frames for function/graph execution. Includes GraphExecutor for tensor operations.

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

- `build/lang/alang` - CLI executable for running `.al` source files
- `build/lang/liblang.so` - Shared library with C API
- `build/py/_py.so` - Python bindings module

## Language Syntax

**Language specification:** See `A_LANG_SPECIFICATION.md` for complete syntax documentation.

A-Lang uses `{ }` for code blocks (C-style, not Python-style indent) and `[ ]` for arrays:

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

## Recent Implementation Updates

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

## Memory Safety Notes

### GC Design Philosophy

The GC uses a hybrid ref-counting + mark-sweep approach:
- **Ref-counting** (`GcRef`/`GcUnref`) eagerly frees objects with refcount=0 (acyclic garbage only)
- **Mark-sweep** (`Collect` → `SweepPhase`) catches all unreachable objects as backup
- The sweep frees non-string objects **regardless of refcount** — refcount only prevents premature RC-free

### Known Trade-offs (Intentional)

1. **LangSlot object ref leak (partially fixed)**: Each native function call that passes/receives objects adds +1 GcRef to the object (via `ConvertVmSlotToAlangSlot` on args + `ApiMakeObject` on result). The args ref is consumed by `CleanupLangSlotArgs`. The result ref (`ApiMakeObject`) was never consumed — **now fixed**: `GcUnref` added in `InstDoCall`/`InstCallMethod` after `ConvertAlangSlotToVmSlot` (`vm.cc`).
2. **ClearChildSlots skips child GcUnref**: When `GcUnref` frees an object (refcount=0), `ClearChildSlots` sets child Slot types to `SlotInvalid` without calling `GcUnref` on children. This prevents cascading frees during destructors. Children are freed by the next GC sweep. Intentional to avoid double-free when both RC and sweep paths collide.
3. **sweeping_ flag removed**: The original `ClearSlot` helper tried to distinguish sweep vs non-sweep GcUnref contexts using a `sweeping_` flag, but this caused heap corruption when native function results triggered RC frees during sweep. Removed in favor of sweep-only child cleanup.

### Crash Risks (Fixed)

- **`LoadNativeModule` missing `GcGuard`** (`vm.cc:8919`): During native module initialization, the namespace Object was created via `GcNew` but not protected by `GcGuard`. If the module's `LangModuleInit` allocates enough to trigger GC, the namespace object could be swept (use-after-free). Fixed by adding `GcGuard _g;` before `GcNew`.

### Pre-existing Known Test Failures (2)

- **`module_dedup/test_diamond.al`**: Module dedup with diamond inheritance — not yet implemented
- **`gc/mem_suite`**: GC memory suite — the `edge` sub-test shows ~40 kB/sample growth from string concatenation patterns; `rc_loop` and `stress_heavy` show marginal growth near the 2.0 kB threshold. This is pre-existing and may be measurement noise or GcString fragmentation.

### Known Test Failures (23 expected failures)

**Unimplemented features:**
1. **Module circular imports** - `test_circular_chain.al`, `test_import_circular.al`

### Multiple Inheritance and Parent Method Calls

**Files modified:**
- `lang/c/compiler/compiler.h` - Changed `baseClassName` (string) to `baseClassNames` (vector)
- `lang/c/compiler/compiler.cc` - Store all base class names, copy attributes from all parents
- `lang/c/compiler/instruction.list` - Added `CallMethodExplicit` instruction
- `lang/c/vm/vm.h` - Added `FindClassCodeIndex` helper and `InstCallMethodExplicit` declaration
- `lang/c/vm/vm.cc` - Implemented MRO method lookup (DFS left-to-right), parent method call handling

**Supported:**
- `class C(A, B)` - Multiple inheritance from multiple parent classes
- MRO (Method Resolution Order): DFS, left-to-right traversal
  - Leftmost parent's method wins when names conflict
  - Handles diamond inheritance by tracking visited classes
- `ParentClass.method()` - Explicit parent method call with implicit `this`
  - Example: `Base.base_method()` calls Base's method on current object
  - `this` binding preserved - method operates on current object's attributes

### String Methods and Slice Syntax

**Files modified:**
- `lang/c/parser/expr.list` - Added `EXPR(Slice)`
- `lang/c/parser/ast_node.h` - Added `Slice` struct (entity, start, end, step)
- `lang/c/parser/ast_node.cc` - Added `ExprType_Slice` in ToString
- `lang/c/parser/expr.h` - Added `MakeSliceExpr()`
- `lang/c/parser/parser.cc` - Modified `ParseSubscript()` to detect `:` for slice syntax
- `lang/c/compiler/instruction.list` - Added `LoadSlice`, `StoreSlice`
- `lang/c/compiler/compiler.h` - Added `CompileSlice` declaration
- `lang/c/compiler/compiler.cc` - Implemented `CompileSlice()` (SlotVoid for omitted bounds)
- `lang/c/ir/compiler.h` / `lang/c/ir/compiler.cc` - Added `CompileSlice` stub
- `lang/c/lexer/literal.cc` - Fixed colon-after-number literal parsing (slice `:` vs type annotation `:`)
- `lang/c/vm/vm.h` - Added `HandleStringMethod`, `InstLoadSlice`, `InstStoreSlice` declarations
- `lang/c/vm/vm.cc` - Implemented string method dispatch, string subscript, string/list slicing

**Supported string methods:**
- `str.upper()` / `str.lower()` — Case conversion
- `str.trim()` — Strip whitespace
- `str.find(sub)` / `str.rfind(sub)` — Find substring position (-1 if not found)
- `str.contains(sub)` — Check if contains substring
- `str.startswith(prefix)` / `str.endswith(suffix)` — Prefix/suffix check
- `str.replace(old, new)` — Replace all occurrences
- `str.split(delim)` — Split into array
- `str.repeat(n)` — Repeat string n times
- `str.reverse()` — Reverse string
- `str.count(sub)` — Count non-overlapping occurrences
- `str.strip(prefix)` / `str.rstrip(suffix)` — Remove prefix/suffix if matching
- `str.slice(start, end, step)` — Functional slice syntax
- `str.len` — String length (attribute)
- `str[i]` — Single character access (supports negative index)

**Slice syntax `[start:end:step]`:**
- `str[:]`, `str[2:]`, `str[:5]`, `str[2:5]` — All forms supported
- Step: `str[::2]`, `str[::-1]`, `str[1:7:2]` — Python semantics
- Negative indices: `str[-5:]`, `str[:-3]`
- Negative step reverses direction: `arr[::-1]`, `arr[4::-1]`
- Expression bounds: `str[start:end:step]` where start/end/step are any expressions
- Out-of-bounds indices clamped (no error)
- Also works for lists: `arr[1:4]`, `arr[::-1]`
- Slice assignment (`arr[1:3] = val`) — Not yet supported

### List/Array Methods

**Files modified:**
- `lang/c/parser/ast_node.h` - Added `step` field to `Slice` struct
- `lang/c/parser/expr.h` - Updated `MakeSliceExpr()` with step parameter
- `lang/c/parser/parser.cc` - Extended `ParseSubscript()` for second colon (step) detection
- `lang/c/compiler/compiler.cc` - `CompileSlice()` pushes 4 slots (entity, start, end, step)
- `lang/c/vm/vm.h` - Added `HandleArrayMethod` + `CallFunctionAndReturn` declarations
- `lang/c/vm/vm.cc` - `HandleArrayMethod` dispatch (including map/filter/reduce), `CallFunctionAndReturn` local execution loop, `InstCallMethod` array dispatch, `InstLoadSlice` step handling, `InstLoadSubscript`/`InstStoreSubscript` negative indices

**Supported list methods:**
- `arr.append(elem)` / `arr.push(elem)` — Add to end (returns self)
- `arr.pop()` / `arr.pop(index)` — Remove and return element
- `arr.insert(index, elem)` — Insert at position (returns self)
- `arr.remove(elem)` — Remove first match (returns self)
- `arr.contains(elem)` — Check membership (returns bool)
- `arr.index(elem)` — Find position (-1 if not found)
- `arr.count(elem)` — Count occurrences
- `arr.sort()` — In-place stable sort (returns self)
- `arr.reverse()` — In-place reverse (returns self)
- `arr.clear()` — Remove all elements (returns self)
- `arr.first()` / `arr.last()` — Get first/last element
- `arr.empty()` — Check if empty (returns bool)
- `arr.min()` / `arr.max()` — Get min/max value
- `arr.sum()` — Sum numeric elements (int or float)
- `arr.join(sep)` — Join as string with separator
- `arr.slice(start, end, step)` — Functional slice (returns new array)
- `arr.flatten()` — Flatten one level (returns new array)
- `arr.unique()` — Deduplicate preserving order (returns new array)
- `arr.map(func)` — Apply function to each element (returns new array, supports closures)
- `arr.filter(func)` — Keep elements where func returns true (returns new array)
- `arr.reduce(func[, initial])` — Accumulate with two-arg function (optional initial value)
- `arr.len` — Array length (attribute)
- `arr[i]` — Subscript with negative index support
- `arr[start:end:step]` — Slice with step (bracket syntax)

**Not yet supported:**
- `arr[1:3] = val` — Slice assignment
- String deletion interfaces — `delete(index)`, `remove(sub)`, `erase(start,end)`, `pop()`
  - These are needed for benchmark/string/ completeness (Phase 2)

### Set

**Files modified:**
- `lang/c/parser/expr.list` - Added `EXPR(Set)`
- `lang/c/parser/ast_node.h` - Added `Set` struct (len, values[]) to ExprNode union
- `lang/c/parser/ast_node.cc` - Added `ExprType_Set` in ToString, ClearExprListMemory for Set
- `lang/c/parser/expr.h` - Added `MakeSetExpr()`
- `lang/c/parser/parser.cc` - Modified ParseDict to produce Set when no `:` after first expression
- `lang/c/parser/ast_visitor.h` - Added `ExprType_Set` visit case
- `lang/c/compiler/compiler.h` - Added `CompileSet()` declaration
- `lang/c/compiler/compiler.cc` - Added `CompileSet()` implementation
- `lang/c/vm/vm.h` - Added `Set` struct (unordered_set<Slot, SlotHash, SlotEqual> members), `setData` on Object, `NewSet()` on ObjectPool, `HandleSetMethod` declaration, SlotHash/SlotEqual functors, updated GetSlotStr/AppendSlotStr
- `lang/c/vm/vm.cc` - `HandleSetMethod` dispatch (15 methods), `InstCallMethod` set dispatch, `InstLoadIntrin`/`InstCallIntrin` set cases, `InstLoadAttr` set .len

**Supported set syntax:**
- `{1, 2, 3}` — Set literal syntax (comma-separated, no colons)
- `set(1, 2, 3)` — Set intrinsic call syntax
- `s.len` — Set length (attribute)
- Set members preserve original types (int/float/bool/string/object); different types are distinct members
- Dict vs Set disambiguation: `{key: val}` = dict, `{expr, expr}` = set, `{}` = empty dict (not set)

**Supported set methods:**
- `s.add(elem)` — Add element (returns self)
- `s.remove(elem)` — Remove element (returns self)
- `s.pop()` — Remove and return arbitrary element
- `s.clear()` — Remove all elements (returns self)
- `s.contains(elem)` / `s.has(elem)` — Check membership (returns bool)
- `s.empty()` — Check if empty (returns bool)
- `s.copy()` — Shallow copy (returns new set)
- `s.union(set)` — Union of two sets (returns new set)
- `s.intersection(set)` — Intersection of two sets (returns new set)
- `s.difference(set)` — Difference of two sets (returns new set)
- `s.to_list()` — Convert to list
- `s.map(func)` — Apply func(elem) to each member (returns new set)
- `s.filter(func)` — Keep members where func(elem) returns true (returns new set)
- `s.join(sep)` — Join members with separator (returns string)
- `s.to_string()` — Set as string representation

**Files modified:**
- `lang/c/parser/expr.list` - Added `EXPR(Dict)`
- `lang/c/parser/ast_node.h` - Added `Dict` struct (len, keys[], values[]) to ExprNode union
- `lang/c/parser/ast_node.cc` - Added `ExprType_Dict` in ToString, ClearExprListMemory for Dict
- `lang/c/parser/expr.h` - Added `DictPattern` namespace, `MakeDictExpr()`
- `lang/c/parser/parser.h` - Added `ParseDict()` declaration
- `lang/c/parser/parser.cc` - Added `ParseDict()` with backtracking, called in `ParseCallAndAttribute()`
- `lang/c/parser/ast_visitor.h` - Added `ExprType_Dict` visit case
- `lang/c/compiler/compiler.h` - Added `CompileDict()` declaration
- `lang/c/compiler/compiler.cc` - Added `CompileDict()` implementation (LoadIntrin + key-value pairs + CallIntrin)
- `lang/c/vm/vm.h` - Added `Dict` struct (unordered_map<Slot, Slot, SlotHash, SlotEqual> entries), `dictData` on Object, `NewDict()` on ObjectPool, `HandleDictMethod` declaration, updated `GetSlotStr`/`AppendSlotStr`
- `lang/c/vm/vm.cc` - `HandleDictMethod` dispatch (18 methods), `InstCallMethod` dict dispatch, `InstLoadIntrin`/`InstCallIntrin` dict cases, `InstLoadSubscript`/`InstStoreSubscript` dict key paths, `InstLoadAttr` dict .len

**Supported dict syntax:**
- `{"key": value}` — Dict literal syntax
- `dict("key", value)` — Dict intrinsic call syntax
- `d[key]` — Dict subscript access (int/float/bool/string/object keys)
- `d[key] = value` — Dict subscript store
- `d.len` — Dict length (attribute)
- Keys preserve original types (int/float/bool/string/object); different types are distinct keys

**Supported dict methods:**
- `d.put(key, val)` / `d.insert(key, val)` — Add or update entry (returns self)
- `d.pop(key[, default])` — Remove and return value (default if key not found)
- `d.remove(key)` — Remove entry (returns self)
- `d.clear()` — Remove all entries (returns self)
- `d.merge(dict)` — Merge another dict into this one (returns self)
- `d.contains(key)` / `d.has(key)` — Check if key exists (returns bool)
- `d.get(key[, default])` — Get value, void/default if not found
- `d.keys()` — Return list of keys
- `d.values()` — Return list of values
- `d.items()` — Return list of [key, value] pair lists
- `d.empty()` — Check if empty (returns bool)
- `d.copy()` — Shallow copy (returns new dict)
- `d.slice(keys_list)` — Return new dict with only specified keys
- `d.map(func)` — Apply func(key, value) to each entry (returns new dict)
- `d.filter(func)` — Keep entries where func(key, value) returns true (returns new dict)
- `d.reduce(func[, initial])` — Accumulate with func(accumulator, key, value)
- `d.join(sep)` — Join keys with separator (returns string)
- `d.to_string()` — Dict as string representation

### SSL Support

The http module uses libhv with OpenSSL enabled (`WITH_OPENSSL=ON`). HTTPS requests via `http.get`/`http.post` work out of the box (libhv is built with `find_package(OpenSSL REQUIRED)`).

## Note: Use `output/bin/al` for Testing, Not `build/lang/al`

The build script copies the final binary and native `.so` modules to `output/`:
- `output/bin/al` — the runnable binary (searches `output/lib/` for native modules)
- `output/lib/libre.so`, `output/lib/libsocket.so`, `output/lib/libhttp.so`, etc. — native modules

Always use `./output/bin/al` when running tests or scripts. The intermediate `build/lang/al` won't
find native modules because `build/lib/` only contains `libhv.so` (the native modules are in
`build/modules/<name>/lib<name>.so` which is not a search path).

### TODO: Support Unicode in Lexer/Parser

- The lexer/parser currently rejects non-ASCII characters in source code (identifiers, operators produce "unrecognized character" errors)
- `chr()` now encodes full Unicode (0–0x10FFFF) as UTF-8 (fixed — no longer modulo 256)
- Banner chars use `chr(codepoint)` directly (e.g., `chr(9617)` for `░`)
- To fix: update lexer to accept UTF-8 multi-byte sequences in identifiers/string literals