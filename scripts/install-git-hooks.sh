#!/bin/sh
# Install the repository git hooks. Idempotent; build.sh / build.ps1 run the
# same setup automatically, so this is only needed outside a build.
# Usage: bash scripts/install-git-hooks.sh

set -e

root="$(git rev-parse --show-toplevel 2>/dev/null || true)"
if [ -z "$root" ]; then
    echo "error: not inside a git repository" >&2
    exit 1
fi

cd "$root"

if [ ! -f ".githooks/commit-msg" ] || [ ! -f ".githooks/pre-commit" ] ||
   [ ! -f ".githooks/post-commit" ]; then
    echo "error: .githooks/commit-msg, .githooks/pre-commit and .githooks/post-commit must exist" >&2
    exit 1
fi

chmod +x .githooks/commit-msg .githooks/pre-commit .githooks/post-commit 2>/dev/null || true

git config core.hooksPath .githooks

echo "git hooks installed (core.hooksPath = $(git config core.hooksPath))"
echo "  commit-msg : commit message format/self-containment/English-only, no co-authored-by (hard block)"
echo "  pre-commit : non-ASCII comments, artifact guard, clang-format strict gate (escape valve ALANG_SKIP_FORMAT=1 is human-only)"
echo "  post-commit: warns if a co-authored-by trailer still landed (hook-skipping tools)"