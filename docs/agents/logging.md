# Agent Reference: C++ Logging System

Split out of AGENTS.md. C++ code logs with the glog-style stream macros from
`lang/common/logger.h`. The macros are `LOG_V/D/I/W/E/F << "msg"`, standing for
verbose/debug/info/warning/error/fatal. A log site below the active level costs
one atomic load, and its argument evaluation is skipped. Runtime configuration
comes from environment variables with the `AL_LOG_*` prefix; the module name is
the parent directory of the source file:

C++ code logs with the glog-style stream macros from `lang/common/logger.h`, the
`LOG_V/D/I/W/E/F << "msg"` family (verbose/debug/info/warning/error/fatal). A
disabled site costs one atomic load and skips argument evaluation. Runtime
configuration is environment driven through the `AL_LOG_*` prefix, and the
module name is the parent directory of the source file:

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

Full reference: `SPEC_zh.md` §19.4. Unit tests: `tests/ut/log/`.
