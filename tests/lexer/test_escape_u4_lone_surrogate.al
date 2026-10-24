#!al
# Guard: a lone high surrogate \uD800 (no following low surrogate) stays a
# compile error so string literals always hold valid UTF-8
# (lang/c/lexer/lexer.cc UnescapeLiteral surrogate handling).
x = "\ud800"
<: "unreachable"
