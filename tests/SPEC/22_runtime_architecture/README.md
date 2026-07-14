# §22 Runtime Architecture — No SPEC Test Cases

This directory corresponds to **§22 ALang 语言底层设计与运行时架构** in `A_LANG_SPECIFICATION.md`.

**This chapter describes the internal implementation architecture of ALang's runtime system**, including:

- Compilation pipeline (lexer → parser → compiler → VM)
- Execution model (stack-based bytecode interpreter)
- Value representation (Slot tagged union)
- Stack frame (Frame) structure
- Garbage collection (hybrid ref-counting + mark-sweep)
- JIT compilation (trace-based, phases 1-3)
- Module and bytecode cache system
- Coroutine and event loop

These are **under-the-hood implementation details** that are not directly testable through ALang source code. They describe how the language runtime works internally, not language syntax or semantics that a user program can validate with `assert()`.

The JIT functionality can be indirectly verified through:

- **Performance benchmarks**: `benchmark/run.sh` with `--jit=enable` vs `--jit=disable`
- **Functional correctness**: `tests/run.sh` must pass identically with JIT enabled and disabled
- **CLI option**: `--jit=disable` must produce exactly the same output as the baseline interpreter

No SPEC test cases are provided for this chapter.
