#!al
# Guard: `5.` (trailing dot) is not a SPEC §2.2 float form, but the
# current lexer emits int 5 + a dangling Separator '.', which the parser
# drops with only a stderr warning while the program still runs (exit 0) —
# a silently different program. Desired: a compile error.
# See reviews/issues/ for the matching entry.
x = 5.
<: x
<: "unreachable"
