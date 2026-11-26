# §23 Runtime Architecture — No SPEC Test Cases

This directory corresponds to **§19 The ALang Implementation and Runtime Architecture (ALang 语言底层设计与运行时架构)** in `SPEC_zh.md`.

This chapter describes the internal implementation architecture of ALang's runtime
system, including:

- Compilation pipeline (lexer → parser → compiler → VM)
- Execution model (stack-based bytecode interpreter)
- Value representation (Slot tagged union)
- Stack frame (Frame) structure
- Garbage collection (ref-counting main path + the trial-deletion cycle collector; the mark-sweep collector stays available as the diagnostic mode)
- JIT compilation (trace-based, x86-64 + ARM64 backends)
- Module and bytecode cache system
- Coroutine and event loop

These are under-the-hood implementation details that are not directly testable
through ALang source code. They describe how the language runtime works internally,
not language syntax or semantics that a user program can validate with `assert()`.

The JIT functionality can be indirectly verified through:

- **Performance benchmarks**: `benchmark/run.sh` with `-j` (default on) vs `-j=disable`
- **Functional correctness**: `tests/run.sh` must pass identically with JIT enabled and disabled
- **CLI option**: `-j=disable` must produce exactly the same output as the baseline interpreter
- **Machine code dump**: `--jit-dump` outputs compiled trace IR + hex bytes to stderr for inspection

No SPEC test cases are provided for this chapter.
