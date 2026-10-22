# Guard (lexer): malformed radix-prefixed literals and digit-identifier
# glue must be compile errors, not silently split into a decimal literal
# plus a bare-name statement. Pinned shapes:
#   x = 0x / 0X / 0o / 0b -> "expected hexadecimal/octal/binary digits after
#   the prefix"
#   x = 0b3 / 0o18 / 0x1G / 123abc / 1e / 1excel -> "invalid numeric literal"
# Valid forms (0x1F, 0o17, 0b1010, 1e18, 1.5e-3, 0.5) keep parsing - see the
# literal tests under tests/SPEC/2_literals.
x = 0x
print("unreachable - the lexer must reject the empty hex prefix")
