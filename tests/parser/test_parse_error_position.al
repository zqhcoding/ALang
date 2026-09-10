#!al
# Guard: unclosed paren spanning lines — the parse error must point at the
# offending token's own position (line 1, col 5 = the `(`), not at EOF or a
# later line (CompileMessage line-number accuracy).
x = (1 +
2
<: "unreachable"
