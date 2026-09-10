#!al
# Guard: UTF-8 continuation of an ASCII keyword prefix.
# "ifπ" must lex as ONE identifier (keyword boundary treats XID_Continue
# bytes as name characters), so the keyword "if" is not mis-split and the
# variable is usable. Pair guard: test_disallowed_symbol_identifier.al.

ifπ = 5
assert(ifπ == 5)

whileβ = 7
assert(whileβ == 7)

# ASCII keyword-prefix identifiers keep working
ifx = 1
assert(ifx == 1)

<: "keyword utf8 boundary PASS"
