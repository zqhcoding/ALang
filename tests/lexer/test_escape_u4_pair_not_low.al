#!al
# Guard: a high surrogate followed by a NON-surrogate \u escape does not
# combine; the result would be a lone surrogate -> compile error
# (lang/c/lexer/lexer.cc UnescapeLiteral surrogate handling).
x = "\ud800\u0041"
<: "unreachable"
