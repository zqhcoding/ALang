# AGENTS.md

This file provides guidance to AI Coding Agent (opencode/codex/claude code/...) when working with code in this repository.

## Build Commands

### Linux & macOS
```bash
bash build.sh                 # Full build (release mode)
bash build.sh -D              # Debug build
bash build.sh -i              # Incremental build (reuse existing build dir)
bash build.sh -A              # Debug build with AddressSanitizer
bash build.sh -r              # Enable RUN_TENSOR feature
```

### Windows
```powershell
.\build.ps1                   # Full build (release mode)
.\build.ps1 -D                # Debug build
.\build.ps1 -i                # Incremental build (reuses cached CMake config)
.\build.ps1 -A                # Debug build with AddressSanitizer
.\build.ps1 -r                # Enable RUN_TENSOR feature
```

### Logging

C++ code logs with the glog-style stream macros from `lang/common/logger.h`:
`LOG_V/D/I/W/E/F << "msg"` (verbose/debug/info/warning/error/fatal). Disabled
sites cost one atomic load and skip argument evaluation. Runtime configuration
is environment driven (`AL_LOG_*` prefix; module name = parent directory of the
source file):

| Variable | Default | Purpose |
|---|---|---|
| `AL_LOG_LEVEL` | `info` | Global threshold: verbose/debug/info/warning/error/fatal |
| `AL_LOG_MODULES` | — | Per-module overrides, e.g. `lexer:debug,vm:off` |
| `AL_LOG_OUTPUT` | `stderr` | Console sink: stderr/stdout/split/none |
| `AL_LOG_FILE` | — | File sink base path (enables file output) |
| `AL_LOG_ROTATE` | `size` | `size` or `daily` rotation |
| `AL_LOG_FILE_MAX` | `10485760` | Max bytes per file (0 = unlimited) |
| `AL_LOG_FILE_COUNT` | `10` | Rotated files kept |
| `AL_LOG_KEEP_DAYS` | `0` | Delete logs older than N days (0 = off) |
| `AL_LOG_FORMAT` | `full` | full / brief / plain |
| `AL_LOG_COLOR` | `auto` | auto(tty)/on/off console colors |
| `AL_LOG_FLUSH` | `auto` | auto flushes Warning+ per line |
| `AL_LOG_ASYNC` | `off` | Background thread writes the file sink |
| `AL_LOG_ASYNC_MAX` | `65536` | Async queue capacity (Error+ bypasses it) |

```bash
AL_LOG_MODULES=vm:debug ./output/bin/al prog.al    # VM debug trace to stderr
AL_LOG_FILE=/tmp/al.log ./output/bin/al prog.al    # additionally write a log file
```

Full reference: `A_LANG_SPECIFICATION.md` §24.4. Unit tests: `tests/ut/log/`.

### Run tests

Linux & macOS:
```bash
bash tests/run.sh             # Two rounds (cache create + cache load)
bash tests/run.sh --single    # Single round
bash tests/run.sh --spec      # Include SPEC validation tests
```

Windows:
```powershell
.\tests\run.ps1               # Two rounds
.\tests\run.ps1 -single       # Single round
.\tests\run.ps1 -spec         # Include SPEC validation tests (requires bash/WSL)
```

### Run benchmarks

Linux & macOS:
```bash
bash benchmark/run.sh                     # All languages
bash benchmark/run.sh --al-only --c-only  # ALang + C only
bash benchmark/run.sh --al-only           # ALang only
```

Windows (ALang only, no C reference):
```powershell
.\benchmark\run.ps1
```

### Run the compiled executable
```bash
./output/bin/al lang/sample/fibonacci_20.al   # Linux/macOS
./output/bin/al lang/sample/llm_sample.al     # Linux/macOS
```

Windows:
```powershell
.\output\bin\al.exe lang/sample/fibonacci_20.al
.\output\bin\al.exe lang/sample/llm_sample.al
```

Always run ALang from `output/bin`, never from `build/`. Module loading depends on the executable-relative
layout `bin/al` -> `../lib/<module>`, which the build directory does not provide reliably.

### Run Python tests
```bash
PYTHONPATH=build/py:py/python python py/python/check_api.py   # Linux/macOS
```

```powershell
$env:PYTHONPATH="build\py;py\python"; python py/python/check_api.py  # Windows
```

## Code Style

- Code comments must be **self-contained**: never reference tracker numbers or process codenames (`issue #N`, `Stage/Phase N`, `Tier N`, red/blue batch labels) — they are meaningless without specific context. Describe the technical content instead; SPEC section references and concrete file paths under `./` are fine.
- Use clang-format with the project's `.clang-format` configuration (Google-based, 2-space indent, 120 column limit)
- Format C++ code before committing: `~/.vscode/extensions/ms-vscode.cpptools-*/LLVM/bin/clang-format -i <file>`
- Do not sort includes (`SortIncludes: false` in .clang-format)
- **ALL comments must be in English only** - Never use Chinese or other non-English text in code comments
- Before committing, verify no non-ASCII characters in comments: `git diff --cached | grep "^+" | grep -P '[^\x00-\x7F]'`
- **All control flow statements (`if`/`else`/`while`/`for`/`elif`) must use braces `{}` even for single-line bodies. Never write `if (cond) stmt;` or `if (cond)\n    stmt;` without braces.**
  // INCORRECT:
  if (condition) statement;

  // CORRECT:
  if (condition) {
    statement;
  }
- **Prefer prefix increment `++i` over postfix `i++`** unless the post-increment behavior is semantically required (e.g., `*it++`, `array[i++]`).
  // INCORRECT:
  for (int i = 0; i < n; i++) { ... }
  count++;

  // CORRECT:
  for (int i = 0; i < n; ++i) { ... }
  ++count;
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

### ALang Source Code (*.al files — the language itself)

- **PascalCase** for: function definitions and calls (e.g., `ParseAction`, `AgentTurn`, `WebSearch`, `TestLenProperty`)
- **camelCase** for: local variables, parameters, class attributes (e.g., `actionPos`, `emptyCount`, `baseVal`)
- **PascalCase** for: class method definitions (e.g., `SetName`, `IsAlive`, `TakeDamage`)
- **camelCase** for: built-in type methods (e.g., `.append()`, `.toString()`, `.startsWith()` — these are lowercase-starting because they're methods on built-in types, not user-defined functions)
- **snake_case NOT allowed** for user-defined identifiers — use PascalCase/camelCase instead
- **File and directory names**: snake_case is allowed (e.g., `test_array_methods.al`, `repl_utils/`, `freeloop)
- String literals are NOT affected by naming conventions — preserve their original content
- **String building: prefer `%"..."` f-string interpolation** (SPEC §16.8) over `+` concatenation when values are embedded, e.g. `<: %"generator error: {msg}\n"` instead of `<: "generator error: " + msg + "\n"`. `{expr}` accepts full expressions (calls, indexing); `{{` / `}}` escape literal braces. Concatenation stays acceptable only for brace-heavy generated templates (e.g. code emitters) where escaping hurts readability, and for joining pre-built line arrays.

### Built-in Method / Intrinsic Names (user-facing API)

- **camelCase** for built-in type methods (e.g., `.toString()`, `.startsWith()`, `.rfind()`, `.toList()`)
- **camelCase** for module function names (e.g., `socket.tcpConnect`, `http.get`, `fs.readFile`, `time.timeNs`, `os.getEnv`)
- **Exception:** `str.rfind()` and `str.rstrip()` are all-lowercase (unlike other built-in methods) — these are the only methods that deviate from camelCase; `str.rFind()`/`str.rStrip()` are rejected with guiding errors pointing to `rfind`/`rstrip`
- **PascalCase** for intrinsic/global functions (e.g., `readLine`, `type`, `range`)
- snake_case names must be **rejected with explicit errors** directing users to the correct form (e.g., `'to_string' is incorrect, use 'toString'`). When adding new built-in methods or intrinsics, also add error checks for common snake_case misspellings.

## Git Commit Rules

**CRITICAL: Only commit files that you actually modified.**

- Git commit messages must be **self-contained**: never reference tracker numbers or process codenames (`issue #N`, `Stage/Phase N`, `Tier N`, red/blue batch labels) — they are meaningless without specific context. Describe the technical content instead; SPEC section references and concrete file paths under `./` are fine.
- Commit message format: subject line + a body of **at most 8 text lines in at most 3 paragraphs** (blank lines don't count toward the 8; at most 2 blank-line separators, i.e. 10 physical lines); larger changes may relax the line count as needed.
- Never commit unrelated files unless specifically asked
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

## Third-Party Library Rules

**NEVER modify third-party vendored library source.** Directories like `modules/http/libhv-src/`, `modules/*/lib*-src/`, and any other vendored third-party code (libhv, PCRE2, OpenSSL, etc.) are strictly read-only. Do NOT edit their `.h`/`.cpp`/`.c` files to add exports, fix bugs, or change behavior — these are upstream sources that must stay stock so the project builds identically across platforms (Linux, macOS, Windows). If a feature needs behavior that the stock third-party API does not expose, solve it in the project's own code (`modules/*/*.cc`, `lang/c/*`) using only the public API the library already provides.

## Development Workflow Rules

**Pre-work (before first subtask each session):**
1. Run `bash tests/run.sh` to record baseline test pass rate — ensures new changes don't break existing functionality
2. Run `bash benchmark/run.sh` (twice, take best ALang(ms) value) to record baseline performance — ensures no performance regression from new features

**Subtask completion workflow:**
1. Complete subtask implementation/analysis (add corresponding test cases for new features)
2. Verify all works AND run full tests to confirm pass rate and benchmark is consistent (no regressions against baseline)
3. Review your changes: is the code reasonable? any redundant or dead code to clean up?
4. Commit code changes AND benchmark data update together in the same commit — never commit benchmark data as a separate commit
5. Move to next subtask

**.alc cache rule:** When modifying compiler or VM code paths (compiler.cc, vm.cc, instruction.list, etc.), stale `.alc` cache files may mask changes. To clear caches:
  - Safe: delete only entry-directory caches — `rm -rf <entry_dir>/.alc` (e.g., `rm -rf agent/freeloop/.alc`)
  - Safe: delete per-test caches — `rm -rf tests/<category>/.alc`
  - **NEVER** run `find . -name "*.alc" -type f -delete` — this destroys pre-compiled standard library modules (e.g., `stdlib/.alc/logging.alc`, `.al/lib/logging.alc`) that have no `.al` source equivalent.
  - Pre-compiled stdlib `.alc` files (under `stdlib/.alc/`, `.al/lib/`) must never be deleted.

  **How stdlib `.alc` files are produced (verified 2026-08-01):**
  - Source of truth is the `.al` source in `stdlib/*.al` (e.g., `stdlib/logging.al`).
  - `bash build.sh` (build.sh:151-199) runs the compiler on each `stdlib/*.al`, which writes the cache to `stdlib/.alc/<module>.alc`, then copies it to `build/stdlib/<module>.alc`.
  - The collect step (build.sh:248-253) copies `build/stdlib/*.alc` into `output/lib/`.
  - The runtime loads stdlib modules from `output/lib/*.alc` (via import path `output/lib`). If `output/lib/logging.alc` is deleted, `import logging` fails with "module 'logging' not found" — the compiler does NOT auto-regenerate it during normal runs.
  - So all three locations are meaningful and must not be hand-deleted without a full `bash build.sh` to regenerate them:
    1. `stdlib/.alc/*.alc` — compiler cache produced from `stdlib/*.al` (build input)
    2. `build/stdlib/*.alc` — build output, copied from `stdlib/.alc/`
    3. `output/lib/*.alc` — runtime-loaded precompiled stdlib modules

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

## Test/Helper Scripts Must Be Written in ALang (Dogfooding)

All test scripts and temporary helper code — mock servers, repro harnesses,
throwaway/one-off tools (e.g. a mock HTTP endpoint, a fixture generator, a
debug driver) — **must be written in ALang** (`.al`), not Python/C/shell.
Run them with `output/bin/al <file>`.

Only fall back to another language when ALang genuinely lacks the needed
capability, and report the missing capability explicitly so it can be
scheduled as a language/stdlib task.

If you would normally reach for Python for a quick mock or helper, first
check the ALang stdlib: `http.get`/`http.post`/`http.serve`, `socket.*`,
`json`, `re`, `fs.*`, `array`, `os.*`, `time.*`, and `pty` for driving
TTY programs/REPLs (see `tests/pty/`).

Rationale: helpers written in ALang dogfood the language. Prefer keeping a
script in ALang even when its gaps make the task awkward — hitting and
working around those gaps in real code is how ALang's defects get **exposed**
so they can be fixed; escaping to Python hides them. Do not "fix" an ALang
shortcoming by switching languages; work around it locally and file/fix the
gap in the runtime.

Exception (mirrors `agent/lama/AGENTS.md`): build/benchmark infrastructure
scripts (`build.sh`, `tests/run.sh`, `benchmark/run.sh`, etc.) are part of
the build system itself and stay in shell/CMake — this rule does not apply
to them.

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

ALang is a programming language implementation, supporting both interpreted bytecode execution and tensor graph computation.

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

## Recent Implementation Updates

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

## JIT Trace Recorder Notes (hard-won, from the M-4 investigation)

- **`TraceRecorder::currentPc_` is the recording instruction's bytecode pc PLUS ONE**: the dispatch loop pre-increments `frame_->pc` (`frame_->pc = ip_ - instsBase` after `++ip_`) before `RecordInstruction` runs. `currentPc_ - 1` is the guarded instruction's own pc; `currentPc_` is its fall-through. Misreading this caused an off-by-one resume during the M-4 fix (the then-branch's first instruction was silently skipped).
- **The interpreter's operand stack is frozen at loop-head depth for the entire compiled run** (compiled traces receive only `vars` + `Frame`). A side-exit resume pc is sound only if (a) the bytecode model's stack depth there equals the loop-head depth — any deeper pops values that were never pushed — and (b) nothing between the resume pc and the guard re-executes a statement the compiled trace already committed (a replayed store or fallback call silently corrupts state; observed: an accumulator incremented once per deopt on top of the compiled execution). New mid-body guards must route through `TraceRecorder::SafeResumePc()` — never hand-pick `currentPc_-1` / `startPc_`.
- **Fallback call results (`IR_CALL_METHOD_RUNTIME`) are raw IR_VOID slots**: the result's runtime type is unknowable at record time. Raw bits flow soundly through stores (`CompileStoreLocal`'s IR_VOID branch); arithmetic/compare/attr-store consumers abort recording at their type checks. Never "type" a fallback result (IR_INT + tag guard) — a runtime type flip makes the guard fail every iteration → per-iteration deopt churn with loop-head replay.
- **Hook asymmetry between dispatch paths**: hot instructions have inline `do_hot_*` copies inside `RunCoroSlice`; cold ones go through `dispatch_table` to the full handlers. A recorder hook placed only in a cold handler creates shape-dependent behavior — the taken-branch abort hook in `COMPARE_JUMP_INST` permanently untraceable-ed every loop whose recorded iteration took a non-fused compare (stack operands) while fused compares (hot copies, no hook) traced fine. Recorder hooks belong in the dispatch loop before dispatch or inside `RecordInstruction`.
- **Tracing is selective — assert traced-ness, don't assume it**: module-frame loops never trace (b0f21b8 gate); direct local-attr loads abort (no flat-attr mapping in caller bytecode); stack-receiver method calls are not whitelisted; fallback results consumed by arithmetic/compares abort. A module-level "fully traced E2E" test silently degrades to interpreter-only — this rotted `test_float_attr_box_guard` and `test_jit_dump_output` undetected. Mark traced-coverage tests with a `<test>.al.jitdump` marker (the harness adds a `--jit-dump` run and the `.expected` "Trace IR" pattern must match).
- **Debugging order for trace coverage**: `TraceRecorder::Abort` logs at error level with the reason, loop key, and positions — plus `--jit-dump` IR dumps (only printed for traces that actually compile; module-level loops print nothing). lldb as the fallback: breakpoints on `TraceRecorder::Abort` / `VM::HandleJitSideExit`, args in registers (x0=this, x1=codeIndex, x2=resume pc, x3=exitId).

## Note: Use `output/bin/al` for Testing, Not `build/lang/al`

The build script copies the final binary and native modules to `output/`:
- `output/bin/al` (or `output/bin/al.exe` on Windows) — the runnable binary
- `output/lib/libre.so` (Linux), `output/lib/libre.dylib` (macOS), `output/lib/libre.dll` (Windows)

Always use `./output/bin/al` (or `.\output\bin\al.exe` on Windows) when running tests or scripts.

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

## Test Execution Rules

When analyzing results from long-running test scripts (`benchmark/run.sh`, `tests/run.sh`, etc.):
- **Never pipe output and re-run** to match different patterns. Always save the full output to a file first, then search the saved file.
- Run once: `bash tests/run.sh > /tmp/testout.txt 2>&1`
- Then search: `grep "pattern" /tmp/testout.txt`
- Delete the temp file when done.

This avoids the severe performance cost and interference of re-running expensive test suites.

**NEVER use `pkill`, `kill`, `killall`, or any process-termination commands.** These can kill unrelated processes (e.g., other user sessions, daemon services, build processes) and cause collateral damage. If a command is hanging or taking too long, let it time out naturally or use the tool's `timeout` parameter.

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

## Performance Optimization Rules

All performance optimizations must follow these rules:

1. **Perf-driven only**: Every optimization must be based on `perf record/report` data showing a specific hotspot. No guess-based or speculative changes. If perf data shows no measurable benefit, revert the change immediately.
2. **No regression**: After each optimization, run `tests/run.sh` (pass rate must not decrease) and `benchmark/run.sh` (no benchmark may regress). If any regression is found, revert before proceeding.
3. **Update AGENTS.md baseline**: After each verified optimization, refresh Machine 1 or Machine 2 benchmark data in AGENTS.md with the new `benchmark/run.sh` results (one run). Use `bash benchmark/run.sh --al-only --c-only` to run ALang and C only (fast, includes C reference time + AL/C ratio). The date must also be updated.
4. **One optimization per commit — code AND benchmark data TOGETHER**: Each optimization gets exactly ONE commit. That single commit MUST contain both the code changes AND the updated benchmark data (from `benchmark/run.sh --al-only --c-only`). **NEVER commit benchmark data as a separate commit.** **NEVER commit code changes without also including the benchmark data update.** The commit message should include key before/after numbers. Verify (tests + benchmark pass), then commit, then move to the next optimization.

### Benchmark Script Options (`benchmark/run.sh`)

The benchmark script supports **combinable flags** that independently control which languages to run:

| Command | Languages Run | C Reference | Verification | Report Format |
|---|---|---|---|---|
| `bash benchmark/run.sh` | All (C, C++, Java, Go, Python, TS+Bun, ALang) | ✓ | All-vs-C | Full comparison table |
| `bash benchmark/run.sh --al-only --c-only` | ALang + C | ✓ | ALang-vs-C | C(ms), AL(ms), AL/C ratio |
| `bash benchmark/run.sh --al-only` | ALang only | ✗ | Skipped | AL(ms) only |
| `bash benchmark/run.sh --c-only` | C only | — | Skipped | C(ms) only |

- **`--al-only`**: Run only ALang benchmarks. Does NOT control C. No C reference, no verification, no ratio.
- **`--c-only`**: Run only C benchmarks. Does NOT control ALang.
- **Combination (`--al-only --c-only`)**: Run both ALang and C. Includes C reference time, correctness verification (ALang output vs C output), and AL/C ratio in the report. **This is the recommended mode for perf-driven optimization work** — fast (no Java/Go/Python/Bun), but provides C time and ratio for comparison.
- **No flags**: Full run with all languages. Slowest but most comprehensive.

## Performance Baseline

### Machine 1: AMD Ryzen 7 9800X3D (ubuntu)

**Environment:** AMD Ryzen 7 9800X3D (8C/16T, 5.27GHz), 46Gi RAM, Ubuntu 24.04, Kernel 7.0.0-28-generic
**Date:** 2026-07-21 | **Binary:** output/bin/al

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 5 | 79 | 15.80x |
| arithmetic/loop | 4 | 18 | 4.50x |
| builtin/conv_int_str | 95 | 343 | 3.61x |
| builtin/len_attr | 4 | 319 | 79.75x |
| builtin/range_iter | 4 | 70 | 17.50x |
| builtin/type_call | 4 | 400 | 100.00x |
| datastruct/dict_get_set | 326 | 4487 | 13.76x |
| datastruct/list_append_pop | 12 | 3328 | 277.33x |
| datastruct/list_index | 4 | 169 | 42.25x |
| datastruct/set_member | 31 | 2355 | 75.96x |
| exception/throw_propagate | 4 | 721 | 180.25x |
| exception/try_catch_hot | 5 | 439 | 87.80x |
| format/fstr_interpolate | 21 | 304 | 14.47x |
| func/closure_capture | 4 | 616 | 154.00x |
| func/default_args | 4 | 280 | 70.00x |
| func/kw_args | 4 | 336 | 84.00x |
| func/recursive_local | 13 | 1979 | 152.23x |
| gc/gc_pause | 4 | 278 | 69.50x |
| gc/gc_throughput | 4 | 628 | 157.00x |
| loop/for_array_sum | 7 | 387 | 55.28x |
| loop/for_range_n | 4 | 7 | 1.75x |
| loop/while_simple | 5 | 25 | 5.00x |
| micro/binop_float | 7 | 315 | 45.00x |
| micro/binop_int | 8 | 496 | 62.00x |
| micro/cmp_jump | 7 | 255 | 36.42x |
| micro/len_call | 4 | 203 | 50.75x |
| micro/local_load_store | 5 | 23 | 4.60x |
| micro/str_subscript | 9 | 246 | 27.33x |
| micro/str_truth | 4 | 86 | 21.50x |
| module/import_cache_hit | 4 | 782 | 195.50x |
| oop/class_instantiate | 4 | 488 | 122.00x |
| oop/inherit_call | 4 | 13 | 3.25x |
| oop/method_dispatch | 4 | 59 | 14.75x |
| oop/mro_call | 4 | 13 | 3.25x |
| recursion/deep | 6 | 272 | 45.33x |
| recursion/fibonacci | 8 | 15 | 1.87x |
| recursion/mutual | 5 | 95 | 19.00x |
| slice/multi_assign | 5 | 923 | 184.60x |
| slice/slice_copy | 4 | 641 | 160.25x |
| slice/slice_step | 22 | 462 | 21.00x |
| string/char_at | 33 | 4260 | 129.09x |
| string/concat | 4 | 9 | 2.25x |
| string/find | 5 | 11 | 2.20x |
| string/repeat | 5 | 7 | 1.40x |
| string/replace | 5 | 9 | 1.80x |
| string/reverse | 5 | 7 | 1.40x |
| string/slice | 4 | 7 | 1.75x |
| string/split | 5 | 9 | 1.80x |
| string/starts_ends | 4 | 748 | 187.00x |
| string/trim_count | 51 | 1034 | 20.27x |
| string/upper | 4 | 10 | 2.50x |
| type_annot/annot_check | 4 | 300 | 75.00x |
| type_annot/parametric_type | 4 | 1724 | 431.00x |

---

### Machine 2: Intel Core i7-8565U (deepin)

**Environment:** Intel Core i7-8565U (4C/8T, 1.80GHz, max 4.60GHz), 15Gi RAM, Linux, Kernel 6.6.84-amd64-desktop-hwe
**Context:** refreshed after the TryRunRecursiveAddSub wrap/termination hardening (dedup of the accidentally doubled recursion computation — see Test Baseline). Single run (`--al-only --c-only`): recursion/fibonacci 14 -> 8 ms (AL/C 1.60x, now better than the pre-regression 11 ms baseline); all other rows within single-run noise (string/char_at read high in this run at 4260 vs 3352 in the prior sweep — direct re-runs give ~3.5 s, transient load). Small-value rows (C <= 7 ms) remain timer-noise dominated.
**Date:** 2026-09-07 | **Binary:** output/bin/al

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 62 | 20.66x |
| arithmetic/loop | 3 | 9 | 3.00x |
| builtin/conv_int_str | 69 | 324 | 4.69x |
| builtin/len_attr | 3 | 259 | 86.33x |
| builtin/range_iter | 3 | 86 | 28.66x |
| builtin/type_call | 3 | 459 | 153.00x |
| datastruct/dict_get_set | 324 | 4000 | 12.34x |
| datastruct/list_append_pop | 9 | 3285 | 365.00x |
| datastruct/list_index | 3 | 163 | 54.33x |
| datastruct/set_member | 23 | 1912 | 83.13x |
| exception/throw_propagate | 2 | 592 | 296.00x |
| exception/try_catch_hot | 3 | 402 | 134.00x |
| format/fstr_interpolate | 15 | 281 | 18.73x |
| func/closure_capture | 2 | 651 | 325.50x |
| func/default_args | 2 | 275 | 137.50x |
| func/kw_args | 3 | 320 | 106.66x |
| func/recursive_local | 10 | 1854 | 185.40x |
| gc/gc_pause | 3 | 233 | 77.66x |
| gc/gc_throughput | 3 | 636 | 212.00x |
| loop/for_array_sum | 3 | 295 | 98.33x |
| loop/for_range_n | 2 | 4 | 2.00x |
| loop/while_simple | 2 | 14 | 7.00x |
| micro/binop_float | 4 | 12 | 3.00x |
| micro/binop_int | 5 | 356 | 71.20x |
| micro/cmp_jump | 3 | 212 | 70.66x |
| micro/len_call | 2 | 195 | 97.50x |
| micro/local_load_store | 3 | 14 | 4.66x |
| micro/str_subscript | 4 | 173 | 43.25x |
| micro/str_truth | 2 | 86 | 43.00x |
| module/import_cache_hit | 2 | 692 | 346.00x |
| oop/class_instantiate | 3 | 1477 | 492.33x |
| oop/inherit_call | 3 | 11 | 3.66x |
| oop/method_dispatch | 3 | 57 | 19.00x |
| oop/mro_call | 3 | 11 | 3.66x |
| recursion/deep | 4 | 209 | 52.25x |
| recursion/fibonacci | 5 | 8 | 1.60x |
| recursion/mutual | 2 | 83 | 41.50x |
| slice/multi_assign | 2 | 795 | 397.50x |
| slice/slice_copy | 3 | 526 | 175.33x |
| slice/slice_step | 19 | 546 | 28.73x |
| string/char_at | 26 | 4260 | 163.84x |
| string/concat | 2 | 5 | 2.50x |
| string/find | 3 | 5 | 1.66x |
| string/repeat | 2 | 4 | 2.00x |
| string/replace | 3 | 5 | 1.66x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 5 | 1.66x |
| string/starts_ends | 2 | 668 | 334.00x |
| string/trim_count | 47 | 889 | 18.91x |
| string/upper | 2 | 5 | 2.50x |
| type_annot/annot_check | 3 | 265 | 88.33x |
| type_annot/parametric_type | 2 | 1690 | 845.00x |

### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-09-04 | **Binary:** output/bin/al
**Context:** recorded after the native-module SPEC alignment series (commits
619b241..7d20a21: os/sys, path, time, re+json, array, pty, debug; tryDepth
function-boundary fix; ForInAdvance unified for-in loop head with the T8
len-hoist removed). Most rows are within single-run noise. Known intentional
delta: loop/for_array_sum 55 -> 62 ms (~13%) — the unified ForInAdvance
dispatch costs a few branch checks per iteration vs the old T8 hoisted-legacy
head; the old hoist broke for-in over SlotIterator values (re.findIter etc.)
and its IsReadOnlyLoopBody helper had a crashing AugAssign union misread, so
correctness won. exception rows unchanged (tryDepth fix does not touch the
hot path).

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 16 | 5.33x |
| arithmetic/loop | 3 | 6 | 2.00x |
| builtin/conv_int_str | 34 | 61 | 1.79x |
| builtin/len_attr | 3 | 50 | 16.66x |
| builtin/range_iter | 3 | 17 | 5.66x |
| builtin/type_call | 3 | 81 | 27.00x |
| datastruct/dict_get_set | 121 | 858 | 7.09x |
| datastruct/list_append_pop | 5 | 644 | 128.80x |
| datastruct/list_index | 3 | 31 | 10.33x |
| datastruct/set_member | 4 | 318 | 79.50x |
| exception/throw_propagate | 3 | 505 | 168.33x |
| exception/try_catch_hot | 3 | 132 | 44.00x |
| format/fstr_interpolate | 10 | 56 | 5.60x |
| func/closure_capture | 3 | 145 | 48.33x |
| func/default_args | 3 | 68 | 22.66x |
| func/kw_args | 3 | 75 | 25.00x |
| func/recursive_local | 5 | 423 | 84.60x |
| gc/gc_pause | 3 | 46 | 15.33x |
| gc/gc_throughput | 3 | 116 | 38.66x |
| loop/for_array_sum | 3 | 62 | 20.66x |
| loop/for_range_n | 3 | 3 | 1.00x |
| loop/while_simple | 3 | 6 | 2.00x |
| micro/binop_float | 3 | 5 | 1.66x |
| micro/binop_int | 3 | 95 | 31.66x |
| micro/cmp_jump | 3 | 53 | 17.66x |
| micro/len_call | 3 | 45 | 15.00x |
| micro/local_load_store | 3 | 6 | 2.00x |
| micro/str_subscript | 3 | 41 | 13.66x |
| micro/str_truth | 3 | 22 | 7.33x |
| module/import_cache_hit | 3 | 155 | 51.66x |
| oop/class_instantiate | 3 | 299 | 99.66x |
| oop/inherit_call | 3 | 6 | 2.00x |
| oop/method_dispatch | 3 | 19 | 6.33x |
| oop/mro_call | 3 | 6 | 2.00x |
| recursion/deep | 3 | 51 | 17.00x |
| recursion/fibonacci | 4 | 6 | 1.50x |
| recursion/mutual | 3 | 17 | 5.66x |
| slice/multi_assign | 3 | 162 | 54.00x |
| slice/slice_copy | 3 | 105 | 35.00x |
| slice/slice_step | 14 | 129 | 9.21x |
| string/char_at | 3 | 727 | 242.33x |
| string/concat | 3 | 3 | 1.00x |
| string/find | 3 | 3 | 1.00x |
| string/repeat | 3 | 3 | 1.00x |
| string/replace | 3 | 3 | 1.00x |
| string/reverse | 3 | 3 | 1.00x |
| string/slice | 3 | 3 | 1.00x |
| string/split | 3 | 3 | 1.00x |
| string/starts_ends | 3 | 118 | 39.33x |
| string/trim_count | 16 | 171 | 10.68x |
| string/upper | 3 | 3 | 1.00x |
| type_annot/annot_check | 3 | 60 | 20.00x |
| type_annot/parametric_type | 3 | 359 | 119.66x |

---

## Test Baseline

**Date:** 2026-09-13 | **Binary:** output/bin/al.exe (Windows)
**Result:** 794/794 passed on Windows via run.ps1 (single round; SPEC 351/351,
GC memory suite 20/20, cache consistency 36/36 + flat-name 10/10, all 12 C++
UTs PASS). The eight parked-FIFO exit tests (tests/io/test_exit_parked_fifo_*.al,
test_exit_with_parked_fifo_read.al) now self-skip on Windows: their scenario
needs a POSIX FIFO created by mkfifo(1) via os.popen, and Windows has no
writer-less FIFO equivalent (opening a pipe path fails immediately), so the
parked-native-I/O exit path cannot be expressed there — previously 6 tests
failed on the missing `mkfifo` and 2 (write, normal_return) false-passed
without touching a FIFO. Each test wraps its scenario in the same runtime
guard pattern as tests/http/test_http_serve_main_blocking.al. Both runners
(run.sh, run.ps1) now count a test whose output contains a line starting with
"SKIP" as skipped-pass — required because these tests carry .expected files,
and it formalizes the skip convention the pty/http tests already use. POSIX
behavior is unchanged (run.sh fully passing on Linux/macOS with the same
tree).

**Date:** 2026-09-13 | **Binary:** output/bin/al
**Result:** 792/792 passed (single round, --no-spec; SPEC 351/351 passed in a
separate run, +8 from the new parked-FIFO exit edge cases). Refreshed after
the exit-teardown fix series: a coroutine parked in a dual-mode background
read/write on a FIFO (no peer) made every process exit path hang — the
sampled stack showed main inside EmergencyReleaseAll's dlclose, running
libfs's static-destruction ~BlockingWorkQueue → Shutdown → pthread_join on a
worker blocked in fopen(open blocks until a writer appears). Fix:
BlockingWorkQueue is now an intentionally leaked heap singleton with no
Shutdown/join, and the VM teardown paths (EmergencyReleaseAll and ~VM) no
longer dlclose/FreeLibrary native modules (a blocked worker would return into
unmapped code after unload; the import-failure dlcloses in
InstImportNativeModule are untouched — a failed init never submitted work).
Additionally, fs.readFile now supports non-seekable streams (FIFOs, pipes):
regular files keep the seek/tell size probe, other streams read until EOF in
a growing buffer (previously "readFile: seek failed"). New tests
(tests/io/): exit(0)/exit(3)/normal-return/uncaught-exception with a parked
FIFO read, multiple parked readers, registerExitHandler still running on the
SystemExit path, a parked fs.writeFile to a reader-less FIFO, and a
writer-completes-before-exit rendezvous (results cross the coroutine boundary
via a shared list — plain name assignment inside a coroutine binds locally).

**Benchmark note:** idle `--al-only` run matches prior Machine-3 magnitudes
(e.g. string/starts_ends 143 ms, type_annot/parametric_type 383 ms); the
series touches only teardown paths and the blocking queue's lifecycle, no hot
loop.

**Date:** 2026-09-12 | **Binary:** output/bin/al
**Result:** 783/783 passed (two rounds; SPEC 351/351 included, +2 from the new
coroutine-state and exception-attr guards). Refreshed after the SPEC-consistency
fix series (docs + tests): coroutine state/input semantics; builtin-function
contracts (assert truthy-check with "assertion failed, got <value>", any/all
container-element truthiness, zero-arg assert no-op, print kwargs rejected at
compile time); "division by zero" message unified across the four VM binary-op
sites; fs walk error contract / readFile BOM strip / touch mtime / open mode
validation implemented; class inheritance from native classes rejected at
compile time with a guiding error; module top-level bare rethrow preserves
exception type/message/exit code; full §20–§22 architecture-doc alignment (Slot
tag table rewritten from vm.h TagValue, strVal freed by VM not the module, cache
format FNV-1a + varint + dependency list, Frame struct matched to vm.h, JIT GP
pool 8(Win)/10(Linux), native-module API count 67, stale line-number references
replaced with function+file names). SPEC test tree de-drifted: stale empty
directory husks from the §12.3 renumber removed (2_basic_syntax, 12_modules,
nine old-numbered dirs under 12_module/3_native/ — all file-less, untracked).

**Benchmark note:** idle re-run matches the 2026-09-07 Machine-2 table
row-for-row (fibonacci 9 ms, char_at 3405 ms, dict_get_set 4042 ms,
gc_throughput 587 ms — all within single-run noise; char_at now agrees with its
documented ~3.5 s direct-measure value). A first run executed immediately after
the ~40-min test suite showed uniform 1.5-2x inflation including the
C-reference rows (the documented load-inflation signature) and was discarded.
No performance regression from the series (expected: changes touch error paths,
docs, and test files only). Machine-2 table intentionally not refreshed.

**Date:** 2026-09-09 | **Binary:** output/bin/al
**Result:** 670/670 passed (single round; 670/670 also under --double earlier in the series). Refreshed after the
exception-handler crash-fix series (found via freeloop: a `#`-commented line in the user's freeloop.json made
`exit(1)` after the config-abort print CRASH the process with glibc "double free or corruption (out)"):

- **Compiler:** `return`/`break`/`continue` inside a catch body leaked the still-live sibling catch/finally handlers
  onto the VM's global handler stack (CompileTry widened `tryDepth_` around the try body only). Fix: the window now
  covers each catch body (+ inline finally) by the live outer handler count.
- **VM hardening:** `ExceptionHandler` records the pushing frame's code index; both handler searches
  (RunCoroSlice + eval routeEvalException) skip stale handlers instead of applying them (a stale handler resumed
  execution at its catchPc inside a FOREIGN frame — silent control-flow hijack, ambiguity-executed neighbor-code
  bytecode, or the heap corruption above). `InstReturnVal` explicit-return now guards the empty operand stack
  (previously `Back()` read one Slot below the buffer — ASAN heap-buffer-overflow, release heap corruption).
- **Parser:** `ParseTry` never recorded positions and `NewStmt()` mallocs without construction, so Try statements
  carried garbage columns; the typed-catch re-throw surfaced them as a gigabyte-long `^~~~` caret flood (~870MB,
  effectively a hang). Fix: `MakeTryStmt` defaults the fields to -1, `ParseTry` captures the `try` token position,
  and `ReportError` clamps the caret span to the source line.
- **stdlib logging:** the default formatter printed `[] ERROR:` for root-logger records (empty name); the
  `[name] ` segment is now omitted when the name is empty. `logging.error()` convenience calls always use the root
  logger, so freeloop's pre-basicConfig startup-abort line is the visible case.
- **freeloop (nested repo):** the four `logging.error(errMsg)` calls immediately before `_FailStartup(errMsg)`
  duplicated the fatal line; removed (STARTUP ABORTED is the single fatal print now). `InitLoggingConfig` cannot
  cover the abort line by design: it runs in main() after the imports, while the abort fires inside the first
  `GetConfig()` at `import agent/core` time (accepted as-is).

New tests: `tests/error/test_return_in_catch_handler_leak.al` (+.expected — the uncaught "fatal" must report with a
caret span, exit 1; pre-fix it was silently swallowed by the stale handler), `tests/error/test_typed_catch_rethrow_span.al`
(+.expected — span pinned to the `try {` line, no caret flood), `tests/exception/test_catch_body_control_flow.al`
(assert-based: return/break/continue inside catch bodies with live siblings, typed-catch fallthrough, leak-shape
stress), `tests/logging/test_formatter.al` extended with the empty-name record assert.

**Benchmark note:** machine under background load (~5-6, opencode/chrome) during verification — absolute rows
inflated uniformly vs the 2026-09-07 idle table (the documented load-inflation signature), so the Machine-2 table is
intentionally NOT refreshed. Same-load interleaved A/B (pre-fix vs post-fix binaries, 7-8 alternating runs each on
dict_get_set / char_at / try_catch_hot / throw_propagate): medians within noise, distributions fully overlapping —
no resolvable delta. By construction the changes touch only catch-body codegen (extra TryExit), handler-pop
bookkeeping (one compare), and the ReturnVal slow path — no hot-loop interaction.

**Older baseline (2026-09-08):** 667/667 passed (macOS single round; Windows x64 single round via run.ps1). Windows suite went 664/667 → 667/667: `ut/http_serve` now builds and passes on Windows (run.ps1 consumes `extra_flags_windows.txt` — MSVC-syntax /I//D flags + the hv.lib import lib from `build\lib\Release`, output\lib prepended to PATH for hv.dll + libssl/libcrypto-4-x64.dll at runtime, and /EHsc added to the UT cl line for the std::chrono/libhv C4530 unwind requirement); `tests/http/test_http_serve_main_blocking.al` self-skips on Windows (`os.getEnv("OS") == "Windows_NT"` guard — its spawn/kill harness is POSIX-only; the os module has no spawn-with-pid API there; serve semantics remain covered on Windows by ut/http_serve); `ut/conpty` passed in-suite. run.ps1 now prints the compiler's own diagnostics on UT build failure (a silent failure previously cost a full remote-debugging session). The jit_recorder UT's 12 deliberate `TraceRecorder::Abort()` calls no longer spam ERROR logs: the harness sets `AL_LOG_MODULES=jit:off` for that UT in both run.sh and run.ps1 (the logger reads AL_LOG_* in a static initializer, before main, so the env must come from the harness).

**Older baseline (2026-09-07):** 663/663 passed (two full rounds; SPEC included). Refreshed after two back-to-back red/green series. First the TryRunRecursiveAddSub series a63ae57..5b482c7 (tests-first: delta<=0 shape SIGSEGV + int64 wrap hardening; new tests: `tests/ut/recursive_addsub/test_recursive_addsub.cc` — heavy UT via the new `RecursiveAddSubTestAccess` friend seam: valid-shape engagement, both-direction int64 overflow wrap parity, delta==0 and delta<0 rejection — and `tests/functions/test_recursive_fastpath_int64_wrap.al` — fast path vs interpreter twins at fib(30) and both overflow directions). Then the M-4 fix series 2882085..5fac738 (safe side-exit resume points, raw-slot fallback results, taken-branch recording instead of the COMPARE_JUMP abort hook, TraceRecorder::Abort observability). The two deliberately-red M-4 repro tests from 2882085 are green: `tests/jit/test_deopt_replay_state.al` (mid-trace deopt no longer replays committed statements — k == 60000 both modes) and `tests/jit/test_trace_branch_taken.al` (taken branches record with a fall-through deopt instead of permanently untraceable-ing the loop; .jitdump asserts 2 Trace IRs). New harness: a `<test>.al.jitdump` marker makes traced-ness an assertable dimension (run.sh adds a --jit-dump run; the .expected "Trace IR" pattern must match). Also new: `tests/jit/test_attr_guard_recover.al` (control group), `tests/jit/test_attr_box_transition_fn.al` (+.jitdump/.jitoff — restores the module-level box-guard E2E that b0f21b8 silently turned interpreter-only), `tests/error/test_div_zero_hot_fn.al` / `test_mod_zero_hot_fn.al` (function-frame versions — the JIT div/mod zero-guards previously had zero firing coverage because the module-level originals never traced).

**Benchmark note:** no regression from the M-4 series (closure_capture 161 vs 158 ms, recursive_local 466 vs 471, method_dispatch 18 vs 18, cmp_jump 54 ms — deltas vs the 2026-09-04 Machine-3 table predate the series; measured twice, same values).

**Known observations (no test failures):**
- `test_http_timeout.al` (SPEC) is startup-race flaky against its delay_server; passes on rerun.
- macOS refuses to exec unsigned binaries named `*.app` (SIGKILL at exec) — the packer now warns when the `-o` name ends in `.app`; under any other name the same image runs.
- M-4 RESOLVED (5fac738): mid-body side exits now resume at safe pcs (SafeResumePc walk: loop-head stack depth + no committed-statement replay) and fallback-call results are raw IR_VOID slots (no tag-guard churn). Residual design notes: fallback results consumed by arithmetic or compares still make the loop untraceable (interpreted — correct, conservative); `EmitGuardNoOverflow` remains dead code.
- Traced-attr coverage remains narrower than the interpreter's: direct local-attr loads and stack-receiver method calls abort recording (no flat mapping / not whitelisted). Loops needing those shapes run interpreted — correct, just not JIT'd.

**Older baseline (2026-09-07, pre-M-4 series):** 650/650 after the audit-fix series a21e951..089c751 (pack command injection, JIT int-division semantics + div/mod zero guards, x86 attr status 32-bit compare, bundle manifest validation, SFX cache ownership/permissions, subnormal float literals, leading-zero floats, consumed-void semantics, SFX TOC hardening).

**Older baseline (2026-09-07, audit-fix series a21e951..089c751):** 650/650 passed (two full rounds). Covered: pack command injection, JIT int-division semantics + div/mod zero guards, x86 attr status 32-bit compare, bundle manifest validation, SFX cache ownership/permissions, subnormal float literals, leading-zero floats, consumed-void semantics, SFX TOC hardening. New tests: `tests/jit/test_div_true_division.al` (+`.jitoff`), `tests/error/test_div_zero_hot_loop.al`, `tests/error/test_mod_zero_hot_loop.al`, `tests/error/test_literal_leading_zero_float.al`, `tests/basic/test_subnormal_float.al`, `tests/ut/pack/test_pack_paths.cc`; `tests/jit/test_inline_void_setter.al` now asserts consumed-void value semantics (x == void).

**Older baseline (2026-09-06):** 640/641 passed (1 known failure — `ut/cli` from the in-progress self-extracting-app work: its step-6 corruption-message assertion fails independent of the lexer/JIT series; confirmed on a tree without those changes). No regressions from the scientific-notation lexer series (aaa541e8) or the JIT recorder series b9c8693..a1e3892 (frame-depth callee skip, real void placeholder, dead-result guard skip, inliner ref-validity gate, int attr-load type guard).

**New coverage in this series (UT infra: `.jitoff` dual-mode marker, `needs_lang_obj`/`extra_sources.txt` heavy-UT builds with a stamped /tmp lang-runtime archive):**
- `tests/ut/lexer` — scientific-notation token boundaries (caught an identifier-as-float lexer bug on first implementation)
- `tests/ut/jit_recorder` — synthetic-VM recorder UT (JitTestAccess seam): void/native/CallDirect skip balance, placeholder is a real node, inlined-store IR shape, ref-validity gate, entry-frame-return abort
- `tests/jit/test_scientific_notation.al`, `tests/basic/test_scientific_notation.al`, `tests/error/test_float_literal_out_of_range.al`
- `tests/jit/test_void_call_skip.al`, `tests/jit/test_inline_void_setter.al`, `tests/jit/test_inline_rollback_void.al` (+`.jitoff` dual-mode)
- `tests/jit/test_float_attr_box_guard.al` — fully-traced box-transition E2E unlocked (traced store of a boxed int64 into a float attr → next traced load deopts; reverse direction via re-record cycles)

**Benchmark baseline: NOT refreshed in this series.** A concurrent task kept the machine at load ~2.4 during verification (all rows inflated ~30% uniformly, including untouched ones). Same-load A/B measurements were used instead: recorder series geomean 1.016 (pre/post inliner gate) and 1.004 (int attr-load guard) — no systematic cost; oop/method_dispatch improved 66 -> 59 ms from the void-fallback deopt fix. Refresh the Machine-2 table when the machine is idle.

**Known failures:**
- `ut/cli` — in-progress self-extracting-app WIP (see above)
- `gc/test_gc_bigstring_container_churn.al`: known open memory issue (big-string container + json churn leak; FAIL_LEAK verdict in `mem_suite`'s `bigstring_container_churn` entry is intermittent — RSS-slope dependent)

**Known perf regression (discovered 2026-09-07, NOT from the network-interface series) — FIXED same day:**
- `recursion/fibonacci` 11 ms → ~210-230 ms (~20x). Bisect: `b0f21b85` (fix(vm): entry-module namespace + fused-op module-global visibility) was the introducing commit — 172eeb3a runs fibonacci at 6-7 ms, b0f21b85 at 208-238 ms (verified via checkout builds + perf: the parent spends 83% in `TryRunRecursiveAddSub`). Root cause: `InstDoCall`'s native-recursion fast path (the `TryRunRecursiveAddSub` entry in vm.cc) was gated on `moduleObject == nullptr`; after b0f21b85 every entry-module function captures the new namespace object, so the gate never passed and the fast path went permanently dead. Fix: drop the moduleObject condition — the accepted 5-instruction shape touches only local[0] and int constants (symbols.size()==1, no global/attr reads), so the callee's defining module is unobservable and the fast path is semantics-preserving (gate now `argsSize == 1 && upvalues == nullptr`, with a comment at the site). b0f21b85 itself was correct and is NOT reverted.

**Resolved since 2026-08-18 (verified passing on 2026-09-05 binary):**
- `gc/mem_suite` → `stress_heavy`: previously recorded FAIL_LEAK — now PASS (steady state stable)
- `gc/mem_suite` → `exception_rethrow`: previously recorded FAIL_CRASH (Issue #2) — now PASS
- `exception/test_rethrow_loop.al`: previously Issue #2 (bare rethrow across coroutine slice) — now passes
- `gc/mem_suite` → `bigstring_container_churn`: previously FAIL_LEAK (unbounded growth, bad_alloc at 2GB ulimit after ~200 iterations) — now PASS after the intern-pool runtime-string fix (2026-09-05)

**Fixed: intern-pool retention of large runtime strings (2026-09-05):**
- Root cause: `GcStringPool::Intern` never evicts and traced strings are permanent GC roots; every runtime string flowing through VM/native boundaries was interned, so unique large strings (json/module returns, f-strings, ToString, input/readLine/readRaw, repr) accumulated forever. This produced the FreeLoop REPL OOM shape (growing history container + per-iteration json churn → ~98% CPU, unbounded RSS).
- Fix: new `VM::MakeDataString(std::string&&)` routes strings by size — ≤256 bytes stay interned (de-duplication preserved for identifiers/keys/short strings), longer ones become unique GC-managed strings (`StoreUnique`) reclaimed once unreachable. Applied at all runtime-data sites: `module_api.cc` LangSlot funnel (all native module string returns), arr/dict/set `toString`, `str()` fallback, f-string interpolation, `chr()`, `repr()`, `format()` fallback, `input()` (both paths), `readLine()` (all 5 branches), `readRaw()` (all 3 branches). Compile-time constants, identifier/name interning, exception metadata, numeric-format buffers, and `InternDeep` (eval-only) remain interned.
- Verification: mem_suite 29/29 (churn entry now two-phase: 150 growing + 150 plateau iterations; pre-fix binary still aborts under 4GB ulimit with FAIL_CRASH, post-fix PASSes with slope ≈ 0 and peak < 300MB).

**Benchmark snapshot (2026-09-05, post-audit series, single run `--al-only --c-only`):**

| arithmetic/heavy | 4 | 70 | 17.50x |
| arithmetic/loop | 3 | 11 | 3.66x |
| builtin/conv_int_str | 75 | 318 | 4.24x |
| builtin/len_attr | 3 | 260 | 86.66x |
| builtin/range_iter | 3 | 68 | 22.66x |
| builtin/type_call | 3 | 464 | 154.66x |
| datastruct/dict_get_set | 309 | 4508 | 14.58x |
| datastruct/list_append_pop | 11 | 3324 | 302.18x |
| datastruct/list_index | 4 | 152 | 38.00x |
| datastruct/set_member | 25 | 2045 | 81.80x |
| exception/throw_propagate | 3 | 712 | 237.33x |
| exception/try_catch_hot | 5 | 457 | 91.40x |
| format/fstr_interpolate | 19 | 333 | 17.52x |
| func/closure_capture | 4 | 726 | 181.50x |
| func/default_args | 3 | 302 | 100.66x |
| func/kw_args | 3 | 353 | 117.66x |
| func/recursive_local | 12 | 1966 | 163.83x |
| gc/gc_pause | 3 | 253 | 84.33x |
| gc/gc_throughput | 3 | 633 | 211.00x |
| loop/for_array_sum | 4 | 306 | 76.50x |
| loop/for_range_n | 3 | 6 | 2.00x |
| loop/while_simple | 4 | 21 | 5.25x |
| micro/binop_float | 6 | 16 | 2.66x |
| micro/binop_int | 6 | 401 | 66.83x |
| micro/cmp_jump | 5 | 229 | 45.80x |
| micro/len_call | 3 | 225 | 75.00x |
| micro/local_load_store | 4 | 18 | 4.50x |
| micro/str_subscript | 6 | 196 | 32.66x |
| micro/str_truth | 3 | 89 | 29.66x |
| module/import_cache_hit | 3 | 786 | 262.00x |
| oop/class_instantiate | 3 | 1704 | 568.00x |
| oop/inherit_call | 3 | 13 | 4.33x |
| oop/method_dispatch | 3 | 54 | 18.00x |
| oop/mro_call | 3 | 13 | 4.33x |
| recursion/deep | 5 | 230 | 46.00x |
| recursion/fibonacci | 7 | 11 | 1.57x |
| recursion/mutual | 3 | 76 | 25.33x |
| slice/multi_assign | 3 | 810 | 270.00x |
| slice/slice_copy | 3 | 531 | 177.00x |
| slice/slice_step | 20 | 582 | 29.10x |
| string/char_at | 29 | 3799 | 131.00x |
| string/concat | 3 | 6 | 2.00x |
| string/find | 4 | 6 | 1.50x |
| string/repeat | 3 | 6 | 2.00x |
| string/replace | 4 | 7 | 1.75x |
| string/reverse | 4 | 12 | 3.00x |
| string/slice | 7 | 14 | 2.00x |
| string/split | 8 | 16 | 2.00x |
| string/starts_ends | 8 | 764 | 95.50x |
| string/trim_count | 44 | 975 | 22.15x |
| string/upper | 3 | 6 | 2.00x |
| type_annot/annot_check | 3 | 293 | 97.66x |
| type_annot/parametric_type | 3 | 1777 | 592.33x |

## graphify

This project has a knowledge graph at graphify-out/ with god nodes, community structure, and cross-file relationships.

When the user types `/graphify`, use the installed graphify skill or instructions before doing anything else.

Rules:
- For codebase questions, first run `graphify query "<question>"` when graphify-out/graph.json exists. Use `graphify path "<A>" "<B>"` for relationships and `graphify explain "<concept>"` for focused concepts. These return a scoped subgraph, usually much smaller than GRAPH_REPORT.md or raw grep output.
- Dirty graphify-out/ files are expected after hooks or incremental updates; dirty graph files are not a reason to skip graphify. Only skip graphify if the task is about stale or incorrect graph output, or the user explicitly says not to use it.
- If graphify-out/wiki/index.md exists, use it for broad navigation instead of raw source browsing.
- Read graphify-out/GRAPH_REPORT.md only for broad architecture review or when query/path/explain do not surface enough context.
- After modifying code, run `graphify update .` to keep the graph current (AST-only, no API cost).

## Troubleshooting: stale binary / .alc cache

When tests fail (or behave inconsistently with latest source), first rule out
staleness before debugging the code:

- **Stale binary**: `output/bin/al.exe` (or `build/lang/al`) may predate
  recent C++ changes (vm/compiler/etc.). Rebuild via `powershell -ExecutionPolicy
  Bypass -File build.ps1` (Windows) or `bash build.sh` (POSIX), then re-run.
- **Stale .alc bytecode cache**: compiled `.alc` cache files under `tests/**/.alc/`
  (and `test_pty.alc` etc.) can shadow source changes. Clear them (they are
  gitignored; `tests/run.ps1` / `tests/run.sh` refresh caches). When adding or
  rewriting a test, delete its `.alc` first so the latest source is compiled.
