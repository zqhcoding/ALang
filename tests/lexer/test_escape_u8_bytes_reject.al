#!al
# Guard: \U unicode escapes are not supported in bytes literals (bytes are
# raw byte data; Python parity) -> compile error
# (lang/c/lexer/lexer.cc UnescapeLiteral, case 'U' isBytes branch).
x = b"\U0001F600"
<: "unreachable"
