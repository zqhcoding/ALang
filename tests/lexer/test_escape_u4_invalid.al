#!al
# Guard: \u escape with a non-hex digit -> invalid \u escape error
# (lang/c/lexer/lexer.cc UnescapeLiteral, case 'u').
x = "\u12g4"
<: "unreachable"
