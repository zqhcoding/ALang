# RED guard (lexer/compiler): malformed radix-prefixed literals and
# digit-identifier glue must be compile errors, not silently split into
# a decimal literal plus a bare-name statement.
#   x = 0x   -> currently x becomes 0 ("0" decimal + bare `x` statement)
#   x = 0b3  -> currently x becomes 0 (b3 becomes a bare-name statement)
#   x = 123abc -> currently x becomes 123 (abc becomes a bare statement)
# Desired: positioned "invalid numeric literal" compile errors.
# Until fixed this test FAILs: the asserts observe the silent wrong
# values instead of the expected compile rejection.
x = 0x
assert(false, "x = 0x must be rejected at compile time (RED guard)")
