#!al
# Guard (SPEC §16.11): `?` is reserved (ternary not implemented) — a clean
# lexer/parser rejection, never a crash.
a = 1 ? 2 : 3
<: "unreachable"
