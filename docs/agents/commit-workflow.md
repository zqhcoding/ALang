# Agent Reference: Commit Workflow

Deep reference for the rules summarized in AGENTS.md "Git Commit Rules" and
"Privacy and Machine-Identity Hygiene". Read when preparing, reviewing or
diagnosing a commit.

## Hook Installation

Git hooks live in `.githooks/`. A clone enforces them once `core.hooksPath`
points there; `build.sh` / `build.ps1` set this automatically and idempotently
on every build, so any machine that has built the repo once gets the same
commit-msg / pre-commit enforcement. The standalone installer is
`scripts/install-git-hooks.sh`, and it is idempotent too. In a repo that has
never been built the hooks are skipped once, silently.

## commit-msg Hook

Enforced on every non-merge commit:

- Every message line — subject and body — within 100 characters.
- Body: ≤ 8 non-blank lines, ≤ 3 paragraphs, ≤ 10 physical lines.
- English only: no non-ASCII bytes anywhere in the message.
- No tracker references (bare `#N`, `issue/ticket/bug/defect` + number), no
  stage/phase/tier/milestone/batch + N labels, no bare `M<N>` tokens, no
  red/blue team labels.
- No `Co-authored-by:` trailers (AI or human attribution). Hard-blocked here;
  `.githooks/post-commit` warns if a tool that skips hooks lands one anyway.

## Completeness Reconciliation

Before staging, run `git status --porcelain` and account for every dirty and
untracked file: each one is staged into the current commit, or consciously
deferred with a note for the next commit or ticket. Reviewing the staged diff
alone is not enough: it checks whether what was staged is right, not whether
everything modified was staged. A leftover the commit description does not
mention is a missed file waiting to break a clean checkout.

## Committed-Tree Build Check for Cross-File Changes

A commit spanning declaration and implementation (headers, ABI, build files)
is verified from the committed tree, not the working tree:

    git worktree add <tmp> HEAD
    # build there per the AGENTS.md command table, then remove the worktree

Incremental builds compile the working tree and are blind to uncommitted
files, so a green local build proves nothing about what a clean checkout will
do. A worktree lacks the gitignored vendored dirs (`modules/*/pcre2-src` and
similar); copy them into the worktree before building, or the build stops on
the network fetch.

## clang-Format Gate and the SKIP_FORMAT Valve

Pre-commit rejects the commit unless every staged C/C++ file is format-clean,
judged against the staged content. Tool discovery order: `ALANG_CLANG_FORMAT`
override, then PATH, then the cpptools bundle glob
(`~/.vscode/extensions/ms-vscode.cpptools-*/LLVM/bin/clang-format`); no tool
found also blocks the commit. Formatting baseline is clang-format 23.x; older
versions (especially < 19) may disagree and make the gate flag files you did
not touch — upgrade the tool instead of reformatting.

`ALANG_SKIP_FORMAT=1` is the single-commit emergency opt-out (prints a
warning). It is human-only: the hook detects agent sessions via env markers
(`OPENCODE`, `AGENT`, `CLAUDECODE`, `CLAUDE_CODE_ENTRYPOINT`, `CURSOR_AGENT`,
`CODEX_SANDBOX`, `GEMINI_CLI`) and rejects the commit even with the valve set.
Agents must never set it.

## Privacy Scan Mechanics (pre-commit)

The pre-commit hook scans ADDED lines of every staged change for structural
patterns (ssh targets with ports, user-rooted home paths, drive-rooted private
checkout roots, LAN IPs, personal email addresses) and for machine-identity
tokens derived from standard system locations on each machine: the local
hostname, the local user name, and the ssh aliases and hosts the operator
actually uses (`~/.ssh/config` Host/HostName tokens and `~/.ssh/known_hosts`
entries, minus wildcards, minus this repo's own remote hosts, minus tokens
already common in the tree). The derivation is zero-config: no alias list is
ever written to disk by an agent, none lives in the tree, and the mechanism
follows the operator's real environment wherever it runs.

The hook is a second net, not the primary control. The agent self-scan before
committing — reviewing the staged diff for the structural patterns and
machine-identity tokens — is part of the commit checklist, same as
`git diff --cached` review. Host-alias shorthand counts as an asset codename:
the single-label nicknames a session uses for its verification machines must
never appear in tracked content — in prose, in reproduction commands, in file
or directory names, or in commit messages; write "the Windows build host /
Windows 实机" style references instead and take machine-specific values from
env vars or `<checkout>` / `<user>` placeholders.

## Issue Ticket Naming and Status Flow

The full protocol lives in `reviews/README.md` §3.2 (file-name forms per
lifecycle stage, status never in the file name, per-ticket purpose matrix and
violation checklist). The pre-commit hook hard-blocks a commit that leaves two
non-resolved tickets sharing a number; the `tofix_issue_<n>_resolved` archive
keeps its pre-rule legacy numbering and is exempt.
