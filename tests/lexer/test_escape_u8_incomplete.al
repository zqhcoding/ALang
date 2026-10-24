#!al
# Guard: \U escape with fewer than 8 hex digits -> incomplete \U escape error
# (lang/c/lexer/lexer.cc UnescapeLiteral, case 'U'; "u8" = 8-digit \U).
x = "\U0001"
<: "unreachable"
