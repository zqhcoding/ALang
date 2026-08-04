CLAUDE.md

## Troubleshooting: stale binary / .alc cache

When tests fail (or behave inconsistently with latest source), first rule out
staleness before debugging the code:

- **Stale binary**: `output/bin/alang.exe` (or `build/lang/alang`) may predate
  recent C++ changes (vm/compiler/etc.). Rebuild via `powershell -ExecutionPolicy
  Bypass -File build.ps1` (Windows) or `bash build.sh` (POSIX), then re-run.
- **Stale .alc bytecode cache**: compiled `.alc` cache files under `tests/**/.alc/`
  (and `test_pty.alc` etc.) can shadow source changes. Clear them (they are
  gitignored; `tests/run.ps1` / `tests/run.sh` refresh caches). When adding or
  rewriting a test, delete its `.alc` first so the latest source is compiled.