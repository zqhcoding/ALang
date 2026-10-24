#!al
# Guard: \u escape with fewer than 4 hex digits -> incomplete \u escape error
# (lang/c/lexer/lexer.cc UnescapeLiteral, case 'u'; "u4" = 4-digit \u to keep
# filenames case-distinct from the 8-digit \U guards, test_escape_u8_*).
x = "\u12"
<: "unreachable"
