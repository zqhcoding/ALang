#!al
# ALang bug: Try statements carried garbage position fields.
#
# Root cause (parser): NewStmt() mallocs the node without construction, so the
# Stmt NSDMI initializers (-1) never run. ParseTry() never set
# lineStart/columnStart/columnEnd, so every instruction emitted by CompileTry
# (TryEnter/TryExit and the typed-catch type-check-failure re-throw) carried
# garbage columns. When a typed catch did not match and the re-throw
# (Inst_Throw -1) surfaced as an unhandled exception, ReportError printed the
# bogus span: a caret line gigabytes long (observed: ~870MB of '~', the
# process effectively hangs).
#
# Fix: (1) ParseTry captures the `try` token position; MakeTryStmt defaults the
# fields to -1. (2) ReportError clamps the caret span to the source line, so a
# garbage position can never flood the output again.
#
# Expected (buggy): "file:2:-1094795585:" + unbounded '~' flood
# Expected (fixed): clean report; span points at the original error (the
# json.parse line); exit 1

try {
  import json
  json.parse("{bad json")
} catch e : str {
  # JSONDecodeError is not a str -> type check fails -> re-throw.
  exit(1)
}
