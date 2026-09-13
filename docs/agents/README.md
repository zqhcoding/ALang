# Agent Docs Index

Deep reference split out of `AGENTS.md`. AGENTS.md keeps only the entry-level
rules that must be live in every agent session; read the matching file here
only when your task touches its area.

| File | Read when |
|---|---|
| [baselines.md](baselines.md) | Benchmarking, perf optimization, "what was the last test pass rate" |
| [architecture.md](architecture.md) | Touching internals (compiler/VM/IR/native modules), platform-specific behavior, memory safety |
| [jit-recorder-notes.md](jit-recorder-notes.md) | Working on the JIT trace recorder, inliner, side-exit resume points |
| [history.md](history.md) | Historical changelog of shipped features (authoritative spec is `A_LANG_SPECIFICATION.md`) |
| [logging.md](logging.md) | C++ logging macros (`LOG_V/D/I/W/E/F`) and `AL_LOG_*` env config |

Git hooks live in `.githooks/` and are enforced per-clone once
`core.hooksPath` points there; `build.sh` / `build.ps1` set this
automatically on every build (idempotent), so any machine that has built the
repo once gets the same commit-msg / pre-commit enforcement. The standalone
idempotent installer is `scripts/install-git-hooks.sh`.