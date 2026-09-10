#!al
# Guard: \x escape missing its second hex digit -> incomplete \x escape error
# (lang/c/lexer/lexer.cc:661-669).
x = "\x"
<: "unreachable"
