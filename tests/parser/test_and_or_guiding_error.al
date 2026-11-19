#!al
# Guard: a bare `and` / `or` identifier must produce a guiding error that
# names the real problem and points at `&&` / `||` (the reference has no and/or
# operators; `not` is a keyword but `and` is not -- the asymmetry invites
# Python-style mistakes).
#
# Current behavior: generic statements-level diagnostics that point at
# unrelated tokens, e.g. for `if a and b { }`:
#   "invalid if statement, expected '{': [Identifier: and]"
# and for call arguments the even less helpful "can not handle token: [,]".
#
# Expected after fix (option (a) of the issue decision): the message mentions
# the operator spelling to use.
if a and b {
  println("unreachable")
}
