#!al
# Regression guard: postfix output operator `expr <:` is NOT valid SPEC syntax,
# but must produce a clear error, never a compiler SEGV.
#
# ParseStdCinCout only handles PREFIX `<:` (statement start). For
# `x <:` (postfix), ParseExpr consumes `x`, leaves `<:` as a dangling token;
# the next ParserCode round matches `<:`, removes it, then ParseExpr() returns
# null -> MakeStdCoutStmt(nullptr) -> CompileStdCout dereferences null value ->
# SEGV in exprHandlers_ operator[].
#
# Guard: the file must compile & fail gracefully with a message, exit != 0,
# never a crash (exit 139 / signal).

function TestPostfixCoutRejected() {
  x = 5
  x <:
  <: "unreachable"
}

TestPostfixCoutRejected()
<: "done"