# AGENTS.md

Guidance for AI coding agents (opencode / codex / Claude Code / ...) working in this repository. This file is loaded into
every agent session, so it stays small: absolute prohibitions first, high-frequency rules next, and a routing table into
the deep reference material in `docs/agents/`. Keep the file within roughly 250 lines at this 120-column wrap: when rules
accumulate, move procedures into `docs/agents/` and register them in the routing table instead of growing this file. The
routing table below is the single index; `docs/agents/README.md` points to it.

Working principle: when unsure of a design or fix route, consult industry best practice first — look up how established
systems solved the same problem, decide from that reference, and do not ask the operator for direction the literature
answers.

## Absolute Prohibitions (strict, no exemption)

- NEVER `git push` (any form, incl. `-f`/`--force`), even when asked.
- NEVER add `Co-authored-by:` trailers (AI or human attribution); hook-blocked by `.githooks/commit-msg`.
- NEVER bypass hooks with `--no-verify` / `-n`; fix the message instead.
- NEVER set `ALANG_SKIP_FORMAT=1` — the format-gate escape valve is human-only.
- NEVER leave `TODO`/`FIXME`/`XXX` or any pending-work marker in code or comments; open defects go to
  `reviews/issues/` tickets.
- NEVER commit machine- or developer-private information (see Privacy).
- NEVER commit crash/watchdog dumps or raw diagnostic logs; distill decisive lines into the ticket inline (see Issue
  Intake).
- NEVER run `pkill`/`kill`/`killall` or any process-termination command; let a command time out or use the tool's timeout
  parameter.
- NEVER run `find . -name "*.alc" -type f -delete` — it destroys pre-compiled stdlib modules with no `.al` source
  equivalent.
- NEVER edit vendored third-party code (`modules/*/lib*-src/`: libhv, PCRE2, cJSON, ... stay stock); solve behavior gaps
  in project code via the public API.
- NEVER stage repro/probe assets outside `tests/`; the former `agent/` directory is removed and stays removed (pre-commit
  blocks `agent/**`).
- NEVER stage files you did not modify; `git add <specific-files>`, never `git add -A` / `git add .`, and never commit
  build artifacts or untracked strays.

Git hooks activate after the first `build.sh`/`build.ps1` run on a machine (sets `core.hooksPath` to `.githooks/`); in a
never-built repo they are skipped once, silently. Hook mechanics: `docs/agents/commit-workflow.md`.

## Agent Docs Routing

The one index. Read the matching file when the task touches its area:

| File | Read when |
|---|---|
| `docs/agents/architecture.md` | Touching internals (compiler/VM/IR/native modules) or platform behavior |
| `docs/agents/baselines.md` | Benchmarking / perf work; last test pass rate and baseline tables |
| `docs/agents/commit-workflow.md` | Committing: hook details, completeness reconciliation, committed-tree build check, privacy scan mechanics |
| `docs/agents/co_mn_debugging.md` | Flaky, hanging or crashing M:N test (watchdog dumps, stress scheduling, TSan, crash-dump reading) |
| `docs/agents/gc-modes.md` | GC mode semantics, collector invariants, collect boundaries, ALANG_NO_COLLECTORS |
| `docs/agents/history.md` | Historical changelog (SPEC_zh.md is authoritative) |
| `docs/agents/jit-recorder-notes.md` | JIT trace recorder, inliner, side-exit resume points |
| `docs/agents/logging.md` | C++ logging macros (`LOG_V/D/I/W/E/F`) + `AL_LOG_*` env config; tests `tests/ut/log/` |
| `docs/agents/memory-debugging.md` | Hunting memory leaks: instrumentation order, rcAudit/canary/REFREC output, A/B runs |
| `docs/agents/testing-coverage.md` | VM test coverage matrix; test suite invocation behavior |
| `docs/agents/tsan.md` | Building and driving ThreadSanitizer on macOS arm64 |
| `reviews/README.md` §3.2 | Filing, numbering or closing an issue ticket (naming, status flow, violation checklist) |

## Git Commit Rules (enforced)

Format (hard-blocked by `.githooks/commit-msg`):

- Subject: single line `type(scope): summary`. Every message line — subject and body — stays within 100 characters.
- Body: ≤ 8 non-blank lines, ≤ 3 paragraphs, ≤ 10 physical lines. No exemption.
- English only; no non-ASCII anywhere in the message.
- Self-contained: no tracker numbers or process codenames — no bare `#N`, no `issue/ticket/bug/defect` + number, no
  `stage/phase/tier/batch N` (including hyphenated `stage-4`), no `M<N>` milestone tokens, no team-color role labels.
  SPEC section refs and paths under `./` are fine.

Content:

- **One problem is one commit, landed complete**: the `reviews/issues/` ticket, its standalone repro case under `tests/`,
  and the fix (when the session reaches it) land together in a single commit — never split a problem into a separate
  `docs(reviews)` filing commit and a `test(...)` repro commit. Minimize the commit count: one complete commit per problem
  over a chain of partial ones. Related fallout (moved helper, missing include, companion cast, build-script signature
  fix) rides in the same commit; unrelated work goes into its own commit.
- Declaration and implementation commit together: a commit that adds or changes a function includes the file that
  declares it.
- Completeness reconciliation (every commit): before staging, run `git status --porcelain` and account for every dirty
  and untracked file — staged into this commit, or consciously deferred with a note. Review `git diff --cached` before
  committing; the staged diff checks what was staged, not whether everything modified was staged.
- Cross-file changes (headers, ABI, build files) are verified from the committed tree, not the working tree — procedure
  in `docs/agents/commit-workflow.md`.
- Perf work is perf-driven only: optimize on `perf record/report` hotspots, never guesses. No regression: `tests/run.sh`
  pass rate must not drop and `benchmark/run.sh --al-only --c-only` must not regress; revert otherwise. One optimization
  per commit — code AND the updated baseline table in `docs/agents/baselines.md` together, key before/after numbers in
  the message; commit only after tests + benchmark verify.

## Style: Code, Naming, Prose (MUST follow)

C++ code:

- Every `if`/`else`/`while`/`for`/`elif` body uses `{}`, even single-line bodies; prefer `++i` over `i++` unless
  post-increment semantics are needed; never suppress unused-result with a `(void)` cast — handle the return value.
- Comments English only, and self-contained: no document section numbers (`SPEC §N.N`), no doc paths, no
  milestone/decision/plan labels, no commit ids, no bare `#N` — embed the rule or topic itself. A full
  `reviews/issues/issue_<n>_*.md` path is the one allowed tracker reference.
- No pending-work markers (`TODO`, `FIXME`, `XXX`, `KNOWN ISSUE`, "kept red"): a guard asserts the contract that is fixed
  and records still-open signals as diagnostic output; the open defect goes to a `reviews/issues/` ticket.
- Format with the project `.clang-format` (Google-based, 2-space, 120 cols); do not sort includes. Generated Unicode
  tables (`lang/common/xid_tables.h`, `lang/common/eaw_tables.h`) keep their `// clang-format off/on` guards; never
  reformat the table region. Baseline is clang-format 23.x — older versions flag files you did not touch; upgrade the
  tool, not the code. Gate and valve mechanics: `docs/agents/commit-workflow.md`.

Naming:

- C++ (`lang/c/`, `modules/`, `lang/ir/`, `lang/rt/`, `py/`): PascalCase for types, structs, function definitions, enum
  values (`LangSlot`); camelCase for locals, params, struct members and getters/setters (`delayMs`); `camelCase_` for
  class member variables (`readyQueue_`); UPPER_SNAKE_CASE for macros (`LANG_SLOT_BOOL`). Preserve C stdlib names
  (`sockaddr_in`, `getaddrinfo`); no `alang_` prefix — use `Lang`. NO snake_case identifiers (except macros / C stdlib
  names).
- ALang (`*.al`): PascalCase for function definitions/calls, class methods (`ParseAction`) and intrinsic/global functions
  (`readLine`, `type`, `range`); camelCase for locals, params, class attributes (`actionPos`), built-in type methods
  (`.toString()`) and module functions (`socket.tcpConnect`) — exceptions all-lowercase: `str.rfind`, `str.rstrip`,
  `time.strftime`. Every function exported by a builtin module (native `RegisterFunctions` table, stdlib source modules)
  MUST be camelCase; never export PascalCase or snake_case builtin APIs. snake_case is not allowed for user identifiers
  (file/dir names may use it); reject snake_case misspellings of built-ins with guiding errors. Prefer `%"..."` f-strings
  (SPEC §2.4) over `+` concatenation when embedding values; concatenation stays OK for brace-heavy templates and joining
  pre-built line arrays.

Prose (specs, tickets, docs, comments, commit messages, chat summaries): plain declarative sentences, one per technical
fact; no marketing tone, no formulaic filler, no bullet-point theater. No self-coined jargon or telegraphic noun stacks;
every term is an established name or a plain phrase that reads without decoding the repo. Process roles use plain names:
the independent verifier is the audit side (审计方), the implementation owner is the developer side (开发方).

## Native Module API (leak gate; details in `docs/agents/architecture.md`)

- Values that never reach the VM must NOT go through `api->MakeString` / `MakeBytes` — those register the buffer for
  call-scope sweep; internal native values (message assembly, paths, error text) use `std::string`, and throw paths free
  message buffers before throwing or assemble as `std::string` and convert at the throw boundary (consumption routes:
  SPEC §22.6).
- `lang/api/lang_module.h` is the native module ABI header: valid C11, shared by the VM and every module, and both
  are built from the same revision. Its growth rules: an entry is appended at the end of its table and is never
  inserted, reordered, removed or changed; a new domain table is one pointer member appended at the end of
  `LangModuleApi`; every struct crossing the module boundary starts with `structSize` and grows by appending
  fields; `LangSlot` keeps its size, and a new value kind is a new type code whose payload fits the existing
  union. The core struct holds the entries every module uses; scenario-specific entries belong to a domain table
  (`coro`, `loop`, `debug`, `vm`, `object`, `policy`). Every fallible entry returns `LangStatus`, and no entry lets
  a C++ exception cross the module boundary. Every header edit migrates every in-tree module, the test native
  modules and `lang/lsp/gen_stubs.cc` together with the header, and updates SPEC §22 in both languages in the same
  commit. Document an entry's contract in the header next to the entry (details in `docs/agents/architecture.md`).

## Build / Test / Benchmark Commands

| Task | Command |
|---|---|
| Full build (release) | `bash build.sh` |
| Debug / ASan debug build | `bash build.sh -D` / `-A` |
| Incremental build (routine changes) | `bash build.sh -i` |
| RUN_TENSOR feature | `bash build.sh -r` |
| Python embedding build (apy/_py host module) | `bash build.sh -y` (default off) |
| Tests (single round, default) | `bash tests/run.sh` (Windows: `tests/run.ps1`) |
| Tests two rounds (cache-load check) | `bash tests/run.sh --double` |
| Tests focused / excluded categories | `--only coroutine,socket` / `--skip gc,http` |
| Tests single case | `--test coroutine/test_co_basic.al` |
| Tests excl. SPEC / skip C++ UTs / mem suite | `--no-spec` / `--no-ut` / `--no-mem` |
| Tests list categories / options help | `--list` / `--help` |
| Benchmarks (all languages) | `bash benchmark/run.sh` |
| Benchmarks ALang+C only (perf work) | `bash benchmark/run.sh --al-only --c-only` |
| Python API check | `PYTHONPATH=build/py:py/python python py/python/check_api.py` (needs `-y` build) |

Run from repo root. Always run ALang from `output/bin/al` (`output/bin/al.exe` on Windows), never from `build/lang/al` —
module loading depends on the executable-relative `bin/al -> ../lib/<module>` layout. Full build only when the build
system itself changed (CMakeLists.txt, new source files); otherwise `-i`. Put a timeout on suite runs:
`timeout 120 bash tests/run.sh`.

Long-running scripts (`tests/run.sh|ps1`, `benchmark/run.sh|ps1`, `build.sh|ps1`, `tests/gc/mem_suite/run.sh`, anything
over a few seconds) run ONCE with output redirected to a file, then the file is searched/read:
`bash tests/run.sh --fresh > /tmp/testout.txt 2>&1`. Inline filters on long-running output (`| grep`, `| tail`,
`| head`) are forbidden — they truncate (SIGPIPE kills runs mid-flight), discard everything unmatched, and tempt
re-execution. One execution = one file; never re-run a suite just to "look at other parts" of the output. Spot-check
reruns of a single test (`--test <file>`) are fine.

## Tests and Test Assets

- Naming: `test_[module]_[feature/function/scene]_[description].al`; the first segment is a meaningful
  module/feature/scene noun (`channel`, `wg`, `mutex`; `tests/coroutine/` uses the `co_` prefix, `tests/class/` uses
  `class_`). Never name a test after a process or a scratch file (`test_audit_*`, `test_cfg_*`, `test_init2` are
  rejected).
- Every test validates with `assert()`; every `FAIL` path must `assert(false)` (non-zero exit). Print-only-FAIL tests are
  rejected.
- **SPEC is the sole authority for implementation-vs-test disputes**: fix the implementation, not the test, when the test
  agrees with SPEC. A guard that contradicts SPEC is corrected to match SPEC with the correction recorded in its ticket.
  Where SPEC is silent, settle the SPEC first (industry best practice, preserving deliberate ALang-specific designs),
  then decide implementation vs test. Never modify a test merely to avoid a failure. A session analyzes and fixes every
  regression or new defect it finds — "pre-existing" is never a reason to skip.
- Evolution items are adopted only on need: implement a language/stdlib change only when current syntax or implementation
  cannot satisfy a real user scenario. Keep documented ALang-specific designs unless they produce silent wrong values or
  crashes. Only delete tests for features explicitly NOT supported (e.g. `do_while`).
- `tests/SPEC/` mirrors `SPEC_zh.md`; update matching SPEC tests when the spec changes. Each `####` heading gets its own
  subdirectory (`tests/SPEC/<chapter>_<name>/<section>_<name>/<subsection>_<name>/`) with a thin test; non-testable
  sections may be skipped. Keep tests for unimplemented features as syntax-parsing tests; add unsupported features to the
  ticket backlog.
- Default to focused runs — NEVER run the full suite routinely (~40min): verify with `--only <categories you touched>`
  plus `--test <file>` for new guards. Full suite only when explicitly asked, at the perf-work gate, or for a periodic
  clean check; when it runs, record result + commit in `docs/agents/baselines.md` (Test Baseline section). Suite
  invocation behavior (checkpoint/resume, cross-round final summary): see `docs/agents/testing-coverage.md`.
- `.alc` caches are gitignored; delete a test's `.alc` before re-running it after a rewrite. Safe deletions:
  entry-directory or per-test caches; stdlib `.alc` files are never hand-deleted — only a full `bash build.sh`
  regenerates them. When tests fail inconsistently with latest source, rule out staleness first: stale binary
  (`output/bin/al` predating C++ changes — rebuild) or stale `.alc` (caches under `tests/**/.alc/` shadow source).
- Test scripts and temporary helpers (mock servers, repro harnesses, fixture generators, debug drivers) are written in
  ALang and run with `output/bin/al <file>` — not Python/C/shell. Check the stdlib first (`http.*`, `socket.*`, `json`,
  `re`, `fs.*`, `array`, `os.*`, `time.*`, `pty`); fall back to another language only when ALang genuinely lacks the
  capability, and report the gap explicitly. Exceptions: build/benchmark infrastructure scripts stay in shell/CMake;
  deliberately zero-ALang control fixtures declare the exception in their README (e.g. `tests/pty/conpty_drop/`).
- Repro and probe assets (issue repro drivers, probe instruments, spike harnesses, A/B fixture apps) live only under
  `tests/`: suite repros in `tests/<category>/test_*.al` (standalone, in-tree, within the per-test budget); host-app
  soaks in `tests/handover/<case>/` with a README — still ALang-driven, prerequisites via env vars, never hardcoded
  absolute paths, run manually, never part of the default suite. Repro cases for externally reported problems reproduce
  with the repo alone; when a problem only reproduces inside a host app, distill an in-tree guard fixture where possible
  and keep the reproduction commands inline in the ticket.
- Liveness probes assert response to input, never raw output growth (a pty is flow-controlled: output stops whenever the
  reader pauses).

## Issue Intake (reviews/issues)

VM/compiler/runtime problems found internally or reported by downstream consumers are registered as tickets under
`reviews/issues/`. Naming, numbering and status flow: `reviews/README.md` §3.2 — the next number is the numeric maximum
over the `issue_<n>_` and `tofix_issue_<n>` families (including `_resolved` files) plus one, never the lexicographic
listing tail; duplicate numbers among non-resolved tickets are hook-blocked, and the `tofix_issue_<n>_resolved` archive
keeps its pre-rule legacy numbering.

- Tickets follow the existing template (title, category, risk, date, status, observed behavior, impact, root-cause
  direction, reproduction commands; body in Chinese). Quote decisive evidence inline; raw logs/dumps may accompany the
  ticket as sibling attachments sharing the `issue_<n>_` prefix, and are removed in the commit that resolves the issue.
- Analysis before filing: every factual claim (counts, states, holders, flag values, reproduction behavior) comes from
  output the filing session actually ran and fully read — never from an earlier session's summary or extrapolation. An
  unfinished investigation is reported in chat instead of committed as an open ticket. Tickets already committed are
  corrected in the same session that discovers the error.
- Filing is intake, not closure: every filed issue is driven to a closed state — root cause located from measured
  evidence, fix implemented, guard green, ticket resolved — whenever that is reachable with the probes and builds
  available to the session. A session that must stop hands the state over in chat (what was measured, what the next probe
  is), never as "filed, work done". The only sanctioned open-ticket exit is a conflict only the audit side can adjudicate
  — a guard premise dispute or a guard-vs-SPEC contradiction, recorded per the style rules above.
- Crash handling: record a subtask for a crash/segfault immediately, finish the current primary task, then investigate
  each recorded crash. Memory-bug workflow: ASan (`-fsanitize=address -g -O1`) stack trace first; optimizer-only crashes
  try `-O2`+ASan then valgrind; path-dependent crashes suggest UAF/overflow — vary paths and sizes. Details:
  `docs/agents/memory-debugging.md`. Always verify a fix with the crashing command AND the full test suite.

## Privacy and Machine-Identity Hygiene (enforced)

Committed content — docs, code, comments, tests, scripts, config, tickets, commit messages — never records machine- or
developer-private information: hostnames, ssh targets/ports, LAN IPs, personal email addresses, usernames, user-rooted
home paths, private checkout layouts, asset/device codenames, including the single-label host nicknames a session uses
for its verification machines (letter-plus-number tags and similar). Reference machines abstractly ("the macOS build
host", "the Windows build host") and take machine-specific values from env vars (`AL_BIN`, `FA_APP_DIR`, `AL_SOAK_*`,
...) or `<checkout>` / `<user>` placeholders; generic placeholders are fine.

- Commit messages count too. Runtime artifacts (logs, dumps, captures, temp scripts) are never committed; do not copy
  their identifying payload into tracked content.
- Scan reused/embedded docs and fixtures for identifying strings before committing; a violation that slips in is removed
  in a hygiene commit of its own.
- Reviewing the rule is not compliance — the staged-diff scan is part of the commit checklist, same as
  `git diff --cached` review. The pre-commit hook scans added lines as a second net (mechanics:
  `docs/agents/commit-workflow.md`).
