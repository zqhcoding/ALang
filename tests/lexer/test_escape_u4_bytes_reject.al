#!al
# Guard: \u unicode escapes are not supported in bytes literals (bytes are
# raw byte data; Python parity) -> compile error
# (lang/c/lexer/lexer.cc UnescapeLiteral, case 'u' isBytes branch).
x = b"\u1234"
<: "unreachable"
