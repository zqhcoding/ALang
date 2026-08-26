#!al
# Regression guard: f-string interpolation must accept a dict literal directly
# inside the interpolation braces.
#
# SPEC: %"..." / f"..." interpolate arbitrary expressions inside {}. Array
# literals ([1, 2, 3]) and parenthesized expressions ((1 + 2)) inside {}
# already compile and print correctly. A dict literal {"dim": true} inside {}
# does NOT: the f-string lexer treats the inner '{' as an unclosed
# interpolation brace and aborts with:
#   error: unmatched '{' in f-string
#
# Two failing forms (both should print the dict value, e.g. "x={dim: true}"):
#   1. bare dict literal directly inside braces
#   2. dict literal as a function-call argument inside braces
#
# This is an A-Lang compiler/lexer defect. Interpolating a dict VARIABLE
# already works, so only the inline literal form is broken.
#
# EXPECTED-FAIL until the parser handles nested { } inside interpolation
# expressions (mirrors tests/operators/test_literal_receiver_method.al).

# Form 1: bare dict literal directly inside {}
s = %"x={ {"dim": true} }"
assert(s == "x={dim: true}")

# Form 2: dict literal as a function-call argument inside {}
function Wrap(s, style) { return s }
s2 = %"x={ Wrap("hi", {"dim": true}) }"
assert(s2 == "x=hi")

<: "PASS: dict literal inside f-string interpolation"
exit(0)
