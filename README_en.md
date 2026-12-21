# ALang

[简体中文](README.md) | English

ALang is a bytecode-interpreted language: source code is compiled to bytecode and executed by a virtual machine, with a JIT compiler built in. It supports both functional and object-oriented programming. The type system is optional: a program may run without annotations, or carry annotations such as `a : int = 5`, in which case the compiler performs type inference and compile-time validation.

The project is under active development. The authoritative language specification lives in [SPEC_zh.md](SPEC_zh.md) / [SPEC_en.md](SPEC_en.md), and the code is released under Apache-2.0.

## Language Features

- Bytecode VM execution with JIT compilation for hot code; compiled bytecode can be cached as `.alc` files and loaded without sources
- Optional type annotations with compile-time validation, including parameterized types such as `list[str]`
- Classes with multiple inheritance; object construction combines attribute initializers with initializer calls, with no constructor methods
- Lightweight coroutines (`co`) for cooperative concurrency and asynchronous I/O, with channel, mutex, atomic, and waitGroup primitives; the runtime supports an M:N parallel mode
- Pure reference-counting memory management with deterministic, immediate object destruction; cycle collectors exist only as optional diagnostic tools
- `try` / `catch` / `finally` / `throw` exception handling with type filtering; runtime errors are classified into built-in exception classes
- Strings stored as UTF-8 and indexed by codepoint; identifiers accept Unicode
- A standard library of 18 native C/C++ modules plus one source module (logging), covering regex, networking, filesystem, processes, codecs, and more

## A Quick Look

```al
function Fib(n) {
  if n <= 1 {
    return n
  }
  return Fib(n - 1) + Fib(n - 2)
}

class Greeter {
  name = "ALang"
  function Greet() {
    return %"Hello, {this.name}!"
  }
}

<: Greeter().Greet() + "\n"
<: %"Fib(20) = {Fib(20)}\n"

wg = waitGroup()
wg.add(2)
co function() {
  <: "worker 1 done\n"
  wg.done()
}
co function() {
  <: "worker 2 done\n"
  wg.done()
}
wg.wait()

try {
  throw ValueError("bad input")
} catch e : ValueError {
  <: %"caught: {e.message}\n"
}
```

Output:

```text
Hello, ALang!
Fib(20) = 6765
worker 1 done
worker 2 done
caught: bad input
```

## Architecture

Execution runs through four stages, with two fast paths branching off (bytecode caching and JIT):

```mermaid
flowchart LR
    A[".al source"] --> B["Lexer"]
    B --> C["Parser"]
    C --> D["Compiler (bytecode)"]
    D --> E["Optimization Passes x15"]
    E --> F["VM interpretation"]
    D -.->|cache| H[(".alc bytecode cache")]
    H -.->|load| F
    E -.->|hot trace recording| I["JIT compilation"]
    I -.->|machine code| F
```

The runtime combines the interpreter, coroutine scheduling, memory management, and an event loop; `al` is the interpreter entry point and `als` the language server:

```mermaid
flowchart TB
    subgraph TOOLS["Tooling"]
        al["al interpreter / compiler"]
        als["als language server (LSP)"]
    end
    subgraph LANG["Language layer"]
        intrin["Built-in functions (no import needed)"]
        subgraph STDLIB["Standard library"]
            native["Native modules: re socket http math array fs path time os json pty sys debug signal codec digest uuid random"]
            srcmod["logging (source module)"]
        end
    end
    subgraph VM["Virtual machine"]
        interp["Bytecode interpreter"]
        jit["JIT compiler"]
        sched["M:N coroutine scheduler"]
        gcm["Reference counting (optional cycle collectors)"]
        evloop["Event loop"]
    end
    VM --> OS["Linux / macOS / Windows"]
```

## Getting Started

Prerequisites: CMake 3.11 or newer and a C++17-capable compiler (MSVC, GCC, or Clang).

On Linux / macOS, build and run:

```bash
bash build.sh
output/bin/al hello.al
```

On Windows use `build.ps1` and run `output\bin\al.exe`.

Common build options:

| Flag | Purpose |
|---|---|
| `-i` | Incremental build (day-to-day development) |
| `-D` | Debug build |
| `-A` | ASan debug build |
| `-r` | Enable the tensor graph runtime (RUN_TENSOR) |
| `-y` | Build the Python embedding module (apy) |

Tests and benchmarks:

```bash
bash tests/run.sh                     # full suite (about 40 minutes)
bash tests/run.sh --only coroutine    # one category only
bash tests/run.sh --test tests/coroutine/test_co_basic.al   # a single case
bash benchmark/run.sh --al-only --c-only   # ALang vs C benchmarks
```

Note: module loading depends on the `output/bin/` layout (`bin/al` locates `../lib/` by relative path), so always run scripts through `output/bin/al` and never execute intermediates from `build/` directly.

## Repository Layout

| Directory | Contents |
|---|---|
| `lang/c` | Compiler and VM core |
| `lang/ir` | JIT intermediate representation and backends |
| `lang/cli` | Command-line entry points for `al` and `als` |
| `lang/api` | Native module C API |
| `lang/lsp` | Language server (LSP) implementation |
| `lang/common` | Shared infrastructure (logging, diagnostics, etc.) |
| `modules/` | Native standard library sources |
| `stdlib/` | Source-level standard library (compiled to `.alc` at build time) |
| `tests/` | Test suites organized by category; `tests/SPEC/` mirrors the spec section by section |
| `benchmark/` | Benchmarks against C implementations |
| `docs/` | Design notes and contributor documentation |
| `repl/` | Read-eval-print loop |
| `py/` | Python embedding |

## Documentation

| Document | Contents |
|---|---|
| [SPEC_zh.md](SPEC_zh.md) / [SPEC_en.md](SPEC_en.md) | The language specification (authoritative reference) |
| [docs/design/](docs/design/) | Design notes: language server (als), exception transport, JIT coverage |
| [docs/agents/](docs/agents/) | Engineering guides for contributors (architecture, GC, debugging methodology; see also [AGENTS.md](AGENTS.md)) |
| [NOTICE](NOTICE) / [LICENSES/](LICENSES/) | License and third-party component information |

## License

This project is released under the [Apache-2.0](LICENSE) license. Third-party component licenses are listed in [NOTICE](NOTICE) and [LICENSES/](LICENSES/).
