#!al
# Guard: a trailing backslash inside a string literal is content per the
# string contract, and every diagnostic column must be a real column number.
# The lexer used to reject the continuation-shaped source with a uint64
# column underflow (18446744073709551614). The negative control pins the
# plain multi-line string still parsing.
src = 'a = "line1 \\\n  tail"\na.len'
# src compiles the backslash-newline form through eval; it must parse and the
# string keeps the backslash and the newline as content.
result = eval(src)
assert(result == 14, "the continuation form must parse as content: len=" + str(result))
plain = "multi
line"
assert(plain.len == 10, "plain multi-line string broke: " + str(plain.len))
println("PASS string continuation column")
