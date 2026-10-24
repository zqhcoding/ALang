#!al
# Guard: a lone LOW surrogate \uDE00 (not preceded by a high surrogate) is
# rejected just like a lone high surrogate
# (lang/c/lexer/lexer.cc UnescapeLiteral surrogate handling).
x = "\ude00"
<: "unreachable"
