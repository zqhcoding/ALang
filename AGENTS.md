# AGENTS.md

Guidance for AI coding agents (opencode / codex / Claude Code / ...) working in this repository.
This file is loaded into every agent session. Detailed reference material lives in
`docs/agents/`; read it on demand.

## Agent Docs Index

| File | Read when |
|---|---|
| `docs/agents/baselines.md` | Benchmarking / perf work; last test pass rate |
| `docs/agents/architecture.md` | Touching internals (compiler/VM/IR/native modules) or platform behavior |
| `docs/agents/jit-recorder-notes.md` | JIT trace recorder, inliner, side-exit resume points |
| `docs/agents/history.md` | Historical changelog (spec is authoritative) |
| `docs/agents/logging.md` | C++ logging macros + `AL_LOG_*` env config |
| `docs/agents/co_mn_debugging.md` | Debugging a flaky, hanging or crashing M:N test: watchdog dumps, stress scheduling, ThreadSanitizer, crash-dump reading |
| `docs/agents/memory-debugging.md` | Hunting memory leaks: which instrumentation to add and in what order, reading rcAudit/canary/REFREC output, full A/B runs |
| `docs/agents/gc-modes.md` | GC mode semantics, collector invariants, collect boundaries, ALANG_NO_COLLECTORS |
| `docs/agents/tsan.md` | Building and driving ThreadSanitizer on macOS arm64: local gate patch, pitfalls, how to look for races, findings |

## Hard Rules (enforced)

| Rule | Enforcement |
|---|---|
| Commit message format / self-containment / English-only | `.githooks/commit-msg` (hard block) |
| **NEVER add `Co-authored-by:` trailers** (any AI attribution: TRAE CLI / Claude / Copilot / Cursor / ... — and no human co-author trailers either) | manual: strict, no exemption; `.githooks/commit-msg` (hard block) + `.githooks/post-commit` (warn) |
| **NEVER bypass hooks with `--no-verify` / `-n`** (add-attribution workarounds included) | manual: strict, no exemption |
| English-only code comments; clang-format clean (hard gate, `ALANG_SKIP_FORMAT=1` opt-out); no build-artifact staging | `.githooks/pre-commit` |
| Only commit files you actually modified | manual: `git add <specific-files>` + `git diff --cached` |
| **NEVER `git push`** (any form, incl. `-f`/`--force`) | manual: strict, no exemption |
| **NEVER use `ALANG_SKIP_FORMAT=1`** (format-gate escape valve is human-only) | manual: strict, no exemption; hook also blocks agent-marked sessions |
| **No private machine/dev info in-tree** (see Machine and Developer Privacy) | manual: scrub before commit; `git diff --cached` review |
| **Repro/probe cases only under `tests/`** (see Repro Case Placement); the `agent/` directory is removed and stays removed | `.githooks/pre-commit` blocks any `agent/**` staging; placement/standalone rules reviewed per commit |
| **NEVER leave `TODO`/`FIXME`/`XXX` or any pending-work marker in code or comments** (see Code Style); every session closes its work — open defects are tracked in `reviews/issues/` tickets, never in comments | manual: strict, no exemption |
| **NEVER file an unanalyzed ticket or write unconfirmed ticket info** (see Issue Intake); every ticket states only what was actually run and fully read, and an unfinished investigation is reported to the operator instead of committed as an open ticket | manual: strict, no exemption |
| **Filing is intake, not closure** (see Issue Intake): every filed issue is driven to a closed state — root cause, fix, green guard, ticket resolved — whenever that is reachable with the probes and builds available to the session; "recorded and committed" is never the terminal state of a defect | manual: strict, no exemption |
| **SPEC is the authority for implementation-vs-test disputes** (see Tests): a session analyzes and fixes every regression or new defect it finds, whoever introduced it — "pre-existing" is never a reason to skip; a guard contradicting SPEC is corrected with recorded evidence, and a SPEC-silent topic is settled in SPEC first | manual: strict, no exemption |
| **Consult industry best practice before choosing a design or fix** when unsure of the route — look up how established systems solved the same problem, decide the design and implementation from that reference, and avoid asking the user for direction the literature answers | manual: strict, no exemption |

Git hooks are active on any machine after its first `build.sh`/`build.ps1` run (sets
`core.hooksPath` to `.githooks/`). In a repo that has never been built the hooks are skipped
once, silently.

## Machine and Developer Privacy (enforced)

- **Committed code, docs, and issue filings must never record machine- or developer-private
  information**: hostnames and ssh targets/ports (e.g. `ssh -pNNNN <host>`), personal home
  directories (user-rooted home paths), private checkout layouts
  (`<home>/repo/<sibling>`-style tilde-rooted repo paths,
  drive-rooted repo paths), usernames or personal email addresses.
- **Reproduction commands must be neutralized**: name platforms generically ("Windows
  host", "macOS arm64") and take machine-specific values from env vars (`AL_BIN`,
  `FA_APP_DIR`, `AL_SOAK_*`, …) or `<checkout>`-style placeholders. Generic placeholders
  (`<drive>:\Users\test`, sample output trimmed to `<home>`) are fine.
- Raw crash dumps never land in-tree (see Defect Evidence): distill decisive lines into
  the ticket inline, then delete the raw file.

## Documentation Prose Style (MUST follow)

- **Plain human written style, no AI tone** (MUST — specs, tickets, docs, comments and all
  prose): write plain declarative sentences like an engineer's technical documentation. No
  marketing tone, no decorative bold chains, no dash chains, no formulaic filler or slogan
  phrases, no bullet-point theater; one plain sentence per technical fact. If a reader would
  stumble over the wording, rewrite the sentence.
- **No self-coined jargon, no telegraphic noun stacks** (MUST — specs, tickets, docs and
  all prose): every term is either an established name or a plain phrase that reads without
  decoding the repo. Invented compressions are forbidden: saying "a net-closure round"
  for the final audit sweep, "a root surface" for the set of GC roots, or "ledger" for
  the allocation bookkeeping. Write the full clause instead. Stiff literal calques are judged the same way: if a human
  engineer would not write the phrase in a normal technical document, it is rewritten.
- **Process roles use plain names** (MUST — specs, tickets, docs, and reports): the
  independent verifier is the audit side (Chinese: 审计方), and the implementation owner is
  the developer side (Chinese: 开发方). Use these role names instead of team-color labels.

## Git Commit Rules (enforced)

- **Subject**: single line, `type(scope): summary`, ≤ 100 chars (e.g. `fix(vm): …`).
- **Body**: ≤ 8 non-blank lines, ≤ 3 paragraphs (blank-line separated), ≤ 10 physical lines
  (blanks included). There is no exemption ("larger changes may relax" is gone).
- **Line length**: every message line — subject and body — stays within 100 characters. Wrap
  body sentences across lines; a body line must never carry a whole paragraph as one physical
  line. Enforced by `.githooks/commit-msg` (any line over the limit rejects the commit).
- **Self-contained**: never reference tracker numbers or process codenames — no
  `issue/ticket/bug/defect` + number or bare `#N`, no `stage/phase/tier/batch N` (including
  hyphenated `stage-4`), no bare milestone numbers (`M<N>`/`m<N>`, e.g. `M0`/`M1` or a
  `feat(m1):` scope), no team-color role labels. SPEC section refs and paths under
  `./` are fine.
- **NEVER add `Co-authored-by:` trailers** — strictly forbidden for agents, even when the
  human asks for it. This covers AI-tool attribution lines (e.g. `Co-authored-by: TRAE
  CLI <...>`) and human co-author trailers alike; they are redundant noise. Hard-blocked
  by `.githooks/commit-msg`; `.githooks/post-commit` warns if one still lands (e.g. a
  tool that skips hooks). Never work around the block via `--no-verify`.
- **NEVER bypass hooks with `--no-verify` / `-n`** — if the commit-msg hook rejects a
  message, fix the message; bypassing the gate to sneak a trailer through is a rule
  violation, not a workaround.
- **English only** (no non-ASCII anywhere in the message).
- **Stage only your own files**: `git add <specific-files>`, never `git add -A`/`git add .`.
  Review `git diff --cached` before committing. Never commit unrelated or untracked files.
- **Commit completeness reconciliation** (every commit): before staging, run
  `git status --porcelain` and account for every dirty and untracked file — each one is
  staged into the current commit, or consciously deferred with a note for the next commit
  or ticket. Reviewing the staged diff alone is not enough: it checks whether what was
  staged is right, not whether everything modified was staged. A leftover the commit
  description does not mention is a missed file waiting to break a clean checkout.
- **Declaration and implementation commit together**: a commit that adds or changes a
  function must include the file that declares it (class member declarations, exported
  API headers) in the same commit. When the declaration edit happened earlier in the
  session than the rest of the change, re-check the header before committing.
- **Committed-tree build check for cross-file changes**: a commit spanning declaration and
  implementation (headers, ABI, build files) is verified from the committed tree, not the
  working tree: `git worktree add <tmp> HEAD`, run the build there, remove the worktree
  afterward. Incremental builds compile the working tree and are blind to uncommitted
  files, so a green local build proves nothing about what a clean checkout will do. A
  worktree lacks the gitignored vendored dirs (`modules/*/pcre2-src` and similar); copy
  them into the worktree before building, or the build stops on the network fetch.
- **Commit by complete feature, not by fragment**: land one commit when a
  feature or fix reaches a complete, verified state, rather than committing
  after every intermediate edit. One problem's related fallout (a helper
  moved to common scope, a missing include, a companion cast, a build-script
  signature fix) belongs in the same commit as the rest of that fix; a stream
  of tiny commits scatters one logical change across the log and makes the
  history hard to review. One problem is one commit: the `reviews/issues/`
  ticket, its standalone repro case under `tests/`, and the fix (when the
  session reaches it) land together in a single commit — never split a
  problem into a separate `docs(reviews)` filing commit and a `test(...)`
  repro commit. Minimize the commit count: prefer one complete commit per
  problem over a chain of partial ones. Unrelated work still goes into its
  own commit.
- **NEVER `git push` — strictly forbidden.** No form of pushing is allowed: `git push`,
  `git push origin`/`<remote>`, `git push <branch>`, `git push --all`, `git push --tags`,
  `git push -f`/`--force`. No exemption, even when explicitly asked — refuse and keep the
  commit local.

## Code Style (enforced: clang-format + pre-commit)

- **No pending-work markers in code or comments**: `TODO`, `FIXME`, `XXX`,
  `KNOWN ISSUE`, "kept red"/"RED until" status notes, or any "to be done later"
  note is forbidden — every session's work must reach a closed state. Guards
  assert the contract that is actually fixed and record the signals that are still
  open as diagnostic output; open defects are tracked in `reviews/issues/` tickets
  (referenced only by full `reviews/issues/issue_<n>_*.md` path), never as
  in-code markers.
- Comments (and user-visible diagnostic strings) must be **self-contained**:
  no external pointers of any kind — no document section numbers (`SPEC §N.N`,
  `sec.N`, `Sec. N`, `N.N.N`), no doc paths (`docs/**/*.md`, `SPEC_zh.md`),
  no milestone/decision/plan labels (`M<N>`, `decision N`, `plan A/B`,
  `stage-N report`), no commit ids/hashes, no bare `#N` ticket numbers.
  Section numbers rot when the referenced document is restructured; embed the
  rule or topic itself in plain words instead (write "the per-call new-value
  contract", not "(SPEC sec.6.2.1)"). A full `reviews/issues/issue_<n>_*.md`
  path is the one allowed tracker reference.
- **Comments English only** (no Chinese or other non-English).
- Prose style (comments, SPEC/doc text, commit messages, issue tickets, chat summaries):
  see Documentation Prose Style above.
- Format C++ with the project `.clang-format` (Google-based, 2-space, 120 cols), e.g.
  `~/.vscode/extensions/ms-vscode.cpptools-*/LLVM/bin/clang-format -i <file>`. Do not sort includes.
- **clang-format gate is hard**: pre-commit rejects the commit unless every staged C/C++ file is
  format-clean, judged against the staged content. Tool discovery: `ALANG_CLANG_FORMAT` override,
  then PATH, then the cpptools bundle glob above; no tool found also blocks the commit.
  `ALANG_SKIP_FORMAT=1` is the single-commit emergency opt-out (prints a warning).
- **`ALANG_SKIP_FORMAT=1` is human-only**: agents must never set it — the hook detects agent
  sessions via env markers (`OPENCODE`, `AGENT`, `CLAUDECODE`, `CLAUDE_CODE_ENTRYPOINT`,
  `CURSOR_AGENT`, `CODEX_SANDBOX`, `GEMINI_CLI`) and rejects the commit even with the valve set.
  Fix the formatting instead.
- Formatting baseline is clang-format 23.x; older versions (especially < 19) may disagree and
  make the gate flag files you did not touch — upgrade your clang-format instead of reformatting.
- Generated Unicode tables (`lang/common/xid_tables.h`, `lang/common/eaw_tables.h`) keep one
  range per line via `// clang-format off/on` guards that `gen_unicode_tables.al` emits around
  the table data. Do not remove the guards or hand-reformat the table region.
- **Every `if`/`else`/`while`/`for`/`elif` body uses `{}`**, even single-line bodies.
- **Prefer `++i` over `i++`** unless post-increment semantics are required.
- **Never suppress unused-result with `(void)` cast** — handle the return value properly.

## Native Module API Ownership (enforced, leak gate)

- **Values that never reach the VM must NOT go through `api->MakeString`/`MakeBytes`.**
  Make* registers the buffer for call-scope sweep; values only handed to the VM
  (return value / `SetAttr` / container element) are transferred there. Internal
  native values (message assembly, paths, error text) use `std::string`.
- **Throw paths bypass the call-end sweep** (C++ unwinding skips it): error
  helpers must free their message buffers before throwing, or assemble the
  message as `std::string` and convert only at the throw boundary.
- Contract details and the three consumption routes are in SPEC §22.6.
- **`lang/api/lang_module.h` is the native module ABI header — its core table
  is frozen (enforced)**: `LangModuleApi` holds ABI data (`structSize`,
  `version`) and function pointers only; call state stays VM-private and is
  reached through `Receiver`, `Module` and the domain tables. Express new
  capability with flags and length-prefixed option structs first, then by
  appending an entry to a domain table (`LangCoroApi`, `LangVmApi`,
  `LangDebugApi`, `LangLoopApi`); never add an entry to the core table and
  never change an existing entry's signature or semantics. Every edit to the
  header is a functional ABI change: say so in the commit body, update SPEC
  §22 in both languages in the same commit, and migrate every in-tree module,
  the test native modules and `lang/lsp/gen_stubs.cc` together with the
  header. Document an entry's contract in the header next to the entry.

## Naming Conventions

### C++ (`lang/c/`, `modules/`, `lang/ir/`, `lang/rt/`, `py/`)
- **PascalCase**: types, structs, function definitions, enum values (`LangSlot`, `SlotBool`).
- **camelCase**: locals, params, struct members (`delayMs`); getters/setters.
- **camelCase_**: class member variables (`readyQueue_`).
- **UPPER_SNAKE_CASE**: macros (`LANG_SLOT_BOOL`).
- Preserve C stdlib names (`sockaddr_in`, `getaddrinfo`). No `alang_` prefix — use `Lang`.
- NO snake_case identifiers (except macros / C stdlib names).

### ALang (`*.al` files themselves)
- **PascalCase**: function definitions/calls, class methods (`ParseAction`, `SetName`).
- **camelCase**: locals, params, class attributes (`actionPos`).
- **camelCase**: built-in type methods (`.toString()`, `.append()`) and module functions
  (`socket.tcpConnect`, `http.get`). Exception: `str.rfind` / `str.rstrip` are all-lowercase,
  as is the C-standard-library name `time.strftime`.
- **camelCase (enforced)**: every function/method exported by a builtin module — native
  modules via the `RegisterFunctions` table in `LangModuleInit`, and stdlib source
  modules — MUST be camelCase (multi-word: `waitSignal`, `getTermSize`; single word:
  `names`, `kill`). NEVER export PascalCase or snake_case builtin APIs.
- **PascalCase**: intrinsic/global functions (`readLine`, `type`, `range`).
- snake_case is NOT allowed for user identifiers (file/dir names may be snake_case). Reject
  snake_case misspellings of built-ins with guiding errors when adding new ones.
- String building: use `%"..."` f-strings (SPEC §2.4) over `+` concatenation when embedding
  values; concatenation stays OK for brace-heavy templates and joining pre-built line arrays.

## Build / Test / Benchmark Commands

| Task | Command |
|---|---|
| Full build (release) | `bash build.sh` |
| Debug build | `bash build.sh -D` |
| Incremental build (routine changes) | `bash build.sh -i` |
| ASan debug build | `bash build.sh -A` |
| RUN_TENSOR feature | `bash build.sh -r` |
| Python embedding build (apy/_py host module) | `bash build.sh -y` (default off) |
| Tests (single round, default) | `bash tests/run.sh` (Windows: `tests/run.ps1`) |
| Tests two rounds (cache-load check) | `bash tests/run.sh --double` |
| Tests excl. SPEC | `bash tests/run.sh --no-spec` |
| Tests focused on categories | `bash tests/run.sh --only coroutine,socket` |
| Tests excl. categories | `bash tests/run.sh --skip gc,http` |
| Tests single case | `bash tests/run.sh --test coroutine/test_co_basic.al` |
| Tests list categories | `bash tests/run.sh --list` |
| Tests options help | `bash tests/run.sh --help` |
| Tests skip C++ UTs / mem suite | `bash tests/run.sh --no-ut` / `--no-mem` |
| Benchmarks (all languages) | `bash benchmark/run.sh` |
| Benchmarks ALang+C only (perf work) | `bash benchmark/run.sh --al-only --c-only` |
| Python API check | `PYTHONPATH=build/py:py/python python py/python/check_api.py` (requires the `-y` embedding build) |

Run from repo root. Full build only when the build system itself changed
(CMakeLists.txt, new source files); otherwise use `-i`.

## Running the Binary

Always run ALang from `output/bin/al` (`output/bin/al.exe` on Windows), NEVER from
`build/lang/al` — module loading depends on the executable-relative layout
`bin/al -> ../lib/<module>`, which the build directory does not provide.

## Tests

- **Test file naming**: `test_[module]_[feature/function/scene]_[description].al`. The first
  segment must be a meaningful module/feature/scene noun of its category (e.g. `channel`,
  `wg`, `mutex` under `tests/coroutine/`; the coroutine directory uniformly uses the `co_`
  prefix; `tests/class/` uses `class_`). Never name tests after a process or a scratch file
  (`test_audit_*`, `test_cfg_*`, `test_init2` are rejected).
- **Every test case validates with `assert()`** — never rely on `FAIL`/`PASS` prints alone;
  every `FAIL` path must `assert(false)` (non-zero exit). Print-only-FAIL tests are rejected.
- **Fix the implementation, NOT the test** — the premise is that the test agrees with
  SPEC. SPEC is the sole authority for implementation-vs-test disputes: a guard that
  contradicts SPEC is corrected to match SPEC, and the correction is recorded in its
  ticket with the SPEC location and measured evidence. Where SPEC is silent, settle the
  SPEC first (industry best practice for the topic, preserving deliberate ALang-specific
  designs), then decide implementation vs test per the settled SPEC. Never modify a test
  merely to avoid a failure. Keep tests for unimplemented features as syntax-parsing
  tests; add unsupported features to the ticket backlog.
- **Evolution items are adopted only on need**: a language/stdlib evolution item is
  implemented only when the current syntax or implementation cannot satisfy a real user
  scenario. Matching other languages for alignment's sake is not a goal; an
  ALang-specific documented design is kept unless it produces silent wrong values or
  crashes.
- Only delete tests for features explicitly NOT supported (e.g. `do_while`).
- Use a timeout to avoid infinite loops: `timeout 120 bash tests/run.sh`.
- **Focused regression for partial changes**: `--only <cats>` / `--skip <cats>` /
  `--test <file>` restrict every round to the selection (a focused run skips the
  SPEC/UT/mem/cache sub-suites unless `--with-suites`/`--spec` is given; `--list`
  shows categories with counts; `--help` the full option list). The full suite
  (all categories, all rounds, all sub-suites) remains the gate before perf
  work lands and for the periodic clean check.
- **Default to focused runs — NEVER run the full suite routinely** (it costs
  ~40min): verify with `--only <categories you touched>` (plus `--test <file>`
  for the new guards), not a full run. Run the full suite only when explicitly
  asked, at the perf-work gate, or for a periodic clean check — and when it
  does run, record the result + commit in `docs/agents/baselines.md` (Test
  Baseline section) so it becomes the rolling baseline.
- **Every invocation ends with a cross-round Final Summary**: per-round
  totals/time, the aggregate failed list tagged with the failing rounds, an
  inconsistency section (failed in one round, passed in another — cache bug in
  `--double`, scheduling bug in the mode rounds) and the slowest tests. Exit
  code 1 on any failure or cross-round inconsistency.
- **Suite runs are checkpointed — never lose progress on interruption** (`tests/run.sh` and
  `tests/run.ps1`): the full output is mirrored to `tests/.run_state/last_run.log` and every
  verdict is appended to a per-round state file (`tests/.run_state/round_<label>.state`) as
  soon as it is known. If a run is interrupted, the next invocation **automatically resumes**:
  tests already recorded PASS are skipped and everything else re-runs; run `--fresh` (ps1:
  `-fresh`) to discard the checkpoint. A round that completes with zero failures deletes its
  own state file, so a finished suite starts fresh next time. Resume-mode runs keep the
  `.alc` caches (they belong to the interrupted run's earlier rounds); do not clear them
  manually between a resumed run's rounds.

## Defect Evidence Goes Into Issue Filings (enforced)

Crash dumps, watchdog dumps, and raw diagnostic logs are **never committed** — not under
`tests/`, not anywhere in the tree. Distill the decisive frames/lines into the
`reviews/issues/issue_<n>_*.md` filing (inline, in the evidence section) and delete the raw
files. A handover case that cannot run in-tree (external app/checkout required) states its
prerequisites in the case README and takes app/binary paths from env vars, never hardcoded
absolute paths. Liveness probes must assert **response to input**, never raw output growth
(a pty is flow-controlled: output stops whenever the reader pauses).

## Test / Helper Scripts Must Be ALang (dogfooding)

Test scripts and temporary helpers (mock servers, repro harnesses, fixture generators, debug
drivers) MUST be written in ALang (`.al`) and run with `output/bin/al <file>` — not
Python/C/shell. Check the stdlib first (`http.*`, `socket.*`, `json`, `re`, `fs.*`, `array`,
`os.*`, `time.*`, `pty`). Only fall back to another language when ALang genuinely lacks the
capability; report the gap explicitly so it can be scheduled as a language/stdlib task.
Exceptions: build/benchmark infrastructure scripts (`build.sh`, `tests/run.sh`,
`benchmark/run.sh`, …) stay in shell/CMake.

## Repro Case Placement (enforced)

Reproduction and probe assets (issue repro drivers, probe instruments, spike harnesses,
A/B fixture apps) live **only under `tests/`** — nowhere else in the tree. The former
`agent/` asset directory is removed; `.githooks/pre-commit` rejects any commit staging
`agent/**`.

- **Suite repros**: `tests/<category>/test_*.al` — standalone, in-tree fixtures only,
  `assert()`-validated, within the per-test budget. Guards never ship as
  TODO-marked expected-red: a guard asserts the contract that is fixed and records the
  signals that are still open as diagnostic output; the unfinished part is tracked in a
  `reviews/issues/` ticket, and the guard goes green in the same session that fixes it.
- **Host-app soaks / acceptance harnesses**: `tests/handover/<case>/` with a README —
  still ALang-driven, prerequisites via env vars, run manually, never part of the default
  suite (see `tests/handover/tide_soak/`).
- **Standalone requirement**: repro cases for externally reported problems MUST reproduce
  with the repo alone — no external checkouts, host applications, or companion components
  in the repro path. If a problem only reproduces inside a host app, distill an in-tree
  guard fixture where possible and keep the reproduction commands inline in the ticket;
  never commit a driver that needs a sibling checkout to run as the repro case.
- Fixtures that are deliberately zero-ALang controls (e.g. `tests/pty/conpty_drop/`)
  declare the dogfooding exception in their README.

## .alc Cache Rules

- Safe: delete entry-directory caches (`rm -rf <entry_dir>/.alc`, e.g. a scratch app's `.alc`)
  or per-test caches (`tests/<category>/.alc`).
- **NEVER** run `find . -name "*.alc" -type f -delete` — it destroys pre-compiled stdlib
  modules (`stdlib/.alc/`, `.al/lib/`) with no `.al` source equivalent. stdlib `.alc` files
  must never be hand-deleted; only a full `bash build.sh` regenerates them.
- `.alc` caches are gitignored; when adding/rewriting a test, delete its `.alc` first.

## Third-Party Vendor Code (do not modify)

`modules/*/lib*-src/` (libhv, PCRE2, cJSON, …) are strictly read-only. Never edit their
`.h`/`.c`/`.cpp` to add exports or fix bugs — keep them stock for cross-platform builds. Solve
behavior gaps in the project's own code (`modules/*/*.cc`, `lang/c/*`) via the public API only.

## Process Safety

- **NEVER use `pkill`, `kill`, `killall`, or any process-termination command** — they can kill
  unrelated processes. Let a command time out or use the tool's `timeout` parameter.
- **Long-running scripts MUST run once with output redirected to a file, then the FILE is
  searched/read. This is mandatory for `tests/run.sh|ps1`, `benchmark/run.sh|ps1`,
  `build.sh|ps1`, `tests/gc/mem_suite/run.sh`, and any command expected to take more than a
  few seconds:**
  - Correct: `bash tests/run.sh --fresh > /tmp/testout.txt 2>&1`, then `rg <pattern>
    /tmp/testout.txt` (delete the file when done).
  - **FORBIDDEN:** `bash tests/run.sh ... | grep ...`, `... | tail -50`, `... | head` —
    inline filters on long-running output. They truncate (SIGPIPE kills runs mid-flight),
    discard everything not matched (a failure outside the filter is invisible), and tempt
    re-execution.
  - **FORBIDDEN: re-running a suite/benchmark/build just to "look at other parts" of the
    output.** One execution = one file; every follow-up question is answered from that
    file. Re-executing wastes minutes and multiplies flaky-timing exposure.
- Spot-check reruns of a SINGLE test (`--test <file>`) are fine — that is a new, focused
  execution, not a filtered repeat of a long one.

## Crash Handling

On crash/segfault/heap corruption:
1. Record a subtask for it immediately, then finish the current primary task.
2. After the primary task, investigate each recorded crash.
3. Memory-bug workflow: ASan (`-fsanitize=address -g -O1`) stack trace first; optimizer-only
   crashes try `-O2`+ASan then valgrind; path-dependent crashes suggest UAF/overflow — vary
   paths and sizes. Always verify a fix with the crashing command AND the full test suite.

## Issue Intake (reviews/issues)

VM/compiler/runtime problems found during internal work or reported by downstream consumers
(e.g. FreeAccess handovers) are registered as tickets under `reviews/issues/`:

1. File name: `issue_<next-number>_<slug>_<YYYYMMDD>.md`. The number space is shared
   across the `issue_<n>_` and `tofix_issue_<n>` families (including `_resolved` files) —
   the next number is the numeric maximum over both families plus one. Never derive it
   from a lexicographic listing tail (`ls | sort | tail` ranks `issue_99` after
   `issue_100` and hands out an already-taken number); extract the numbers and take the
   numeric maximum. The pre-commit hook hard-blocks a commit that leaves two
   non-resolved tickets sharing a number; the `tofix_issue_<n>_resolved` archive keeps
   its pre-rule legacy numbering and is exempt. The naming and status-flow protocol is
   specified in
   `reviews/README.md` §3.2 (file-name forms per lifecycle stage, status never in the
   file name, per-ticket purpose matrix and violation checklist in §3.2.5).
2. Ticket body follows the existing template: title (`#N — [module/risk] summary`), category,
   risk, date, status, observed behavior (measured), impact, root-cause direction, and
   reproduction commands (body in Chinese, matching the repo's docs).
3. Quote decisive evidence inline (backtrace fragments, counters, timelines). Raw log/dump
   files may accompany the ticket as sibling attachments named with the same `issue_<n>_`
   prefix, and MUST be removed in the commit that resolves the issue.
4. Standalone reproduction cases still belong under `tests/<matching-module>/` per the
   Repro Case Placement rules (standalone, in-tree fixtures only; RED for open bugs);
   when the problem only reproduces inside a host application (e.g. the downstream
   event loop), keep the reproduction commands inline in the ticket instead — never
   commit a driver that needs a sibling checkout or companion app to run.
5. **Analysis before filing (enforced)**: a ticket is written only after the investigation
   reached a conclusion the evidence supports — every factual claim in the ticket (counts,
   states, holders, flag values, reproduction behavior) must come from output the filing
   session actually ran and fully read, never from an earlier session's summary or an
   extrapolation. A ticket that states a cause not proven by the listed evidence is
   wrong information in the ledger, and a defect handed to the operator as "open, cause
   unknown" after a session that COULD have run the next probe is a mess dump: run the
   decisive probe first (instrumentation, targeted logging, one more build) and file the
   measured conclusion, or report to the operator in chat instead of filing. Tickets
   already committed get corrected in the same session that discovers the error — never
   left for the reader to discover.
6. **Filing is intake, not closure (enforced)**: an open ticket is never a finished
   deliverable. Every issue a session files or works on must be driven toward a closed
   state — root cause located from measured evidence, fix implemented, guard green,
   ticket resolved — and the session commits that closure when it is reachable with the
   probes and builds available to it. Committing the ticket itself while the next
   decisive probe or the fix is still available to run is the lazy path this rule
   forbids; a session that must stop with the ticket open hands the state over in chat
   (what was measured, what the next probe is), never as "filed, work done". The only
   sanctioned exit that leaves a ticket open is a conflict only the audit side can
   adjudicate — a guard premise dispute or a guard-vs-SPEC contradiction — recorded per
   the Code Style rule; for those the recorded conflict plus the handover IS the
   closure, and the implementation keeps running per SPEC.

## Performance Work

1. **Perf-driven only**: optimize based on `perf record/report` hotspots, never guesses. Revert
   if no measurable benefit.
2. **No regression**: after each optimization run `tests/run.sh` (pass rate must not drop) and
   `benchmark/run.sh --al-only --c-only` (no benchmark may regress). Revert otherwise.
3. **One optimization per commit** — code AND updated baseline table in `docs/agents/baselines.md`
   (with the date) TOGETHER. NEVER commit baseline data separately or code without the data.
   Message includes key before/after numbers.
4. Commit only after tests + benchmark verify, then proceed.

## SPEC Test Maintenance

`tests/SPEC/` mirrors `SPEC_zh.md`. When the spec changes, update the matching
SPEC tests in sync. Tests use `assert()`; if implementation disagrees with spec, write the test
as the spec says — a spec/impl divergence is an open defect tracked in a `reviews/issues/`
ticket (never as an in-comment marker), and the guard asserts the fixed contract while
recording the divergence as diagnostic output. Non-testable sections can be skipped. Each `####` heading gets its own subdirectory under
`tests/SPEC/<chapter>_<name>/<section>_<name>/<subsection>_<name>/` with a thin test.

## Logging (C++)

Logs use `LOG_V/D/I/W/E/F` from `lang/common/logger.h`; config is env-driven (`AL_LOG_*`, module
name = parent dir). Full table and examples: `docs/agents/logging.md`. SPEC §19.4; tests
`tests/ut/log/`.

## Troubleshooting: Stale Binary / .alc Cache

When tests fail or behave inconsistently with latest source, rule out staleness first:
- **Stale binary**: `output/bin/al` may predate C++ changes — rebuild (`bash build.sh` /
  `build.ps1`), then re-run.
- **Stale `.alc`**: caches under `tests/**/.alc/` shadow source changes — clear them (gitignored;
  the run scripts refresh caches). Delete a rewritten test's `.alc` before re-running.
## Privacy and Machine-Identity Hygiene (MUST follow)

Never write machine names, hostnames, user names, user-rooted paths, SSH
aliases, ports, LAN IPs, or asset/device codenames into commit-tracked
content: docs, code, comments, tests, scripts, config, issue tickets, or
commit messages. Reference things abstractly instead: "the macOS build
host", "the Linux build host", "the Windows build machine", "the container
build host", `<user>`.

- Commit messages count too; keep them self-contained without identifiers.
- Runtime artifacts (logs, dumps, captures, temp scripts) are never
  committed; do not copy their identifying payload into tracked content.
- Scan reused/embedded docs and fixtures for identifying strings before
  committing; if a violation slips in, remove it in a hygiene commit of
  its own.
- **Host-alias shorthand is an asset codename**: the single-label nicknames
  a session uses for its verification/build machines (letter-plus-number
  style tags and similar) must never appear in tracked content - in prose,
  in reproduction commands, in file or directory names, or in commit
  messages. Write "the Windows build host / Windows 实机", "the Linux
  build host / Linux 主机", "macOS (arm64)" instead, and use `<checkout>` /
  `<user>` placeholders for machine-specific values.
- **Machine enforcement**: the pre-commit hook scans ADDED lines of every
  staged change for structural patterns (ssh targets with ports, user-rooted
  home paths, drive-rooted private checkout roots, LAN IPs, personal email
  addresses) and for machine-identity tokens derived from standard system
  locations on each machine: the local hostname, the local user name, and
  the ssh aliases and hosts the operator actually uses (`~/.ssh/config`
  Host/HostName tokens and `~/.ssh/known_hosts` entries, minus wildcards,
  minus this repo's own remote hosts, minus tokens already common in the
  tree). The derivation is zero-config - no alias list is ever written to
  disk by an agent, none lives in the tree, and the mechanism follows the
  operator's real environment wherever it runs.
- **Agent self-scan before committing**: when staging docs, tickets, or
  prose of any kind, review the staged diff for the structural patterns and
  machine-identity tokens above. Reading the rule is not compliance - the
  scan is part of the commit checklist, same as `git diff --cached` review.
