#!al
# Guard: \U escape beyond U+10FFFF -> invalid \U escape error
# (lang/c/lexer/lexer.cc UnescapeLiteral, case 'U' range check).
x = "\U00110000"
<: "unreachable"
