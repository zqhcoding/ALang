#!al
# Stage 3: operator precedence/associativity 100% matrix (SPEC §15).
#
# Every adjacent level pair is pinned with a DISCRIMINATING expression
# (the two candidate parsings yield different values). Bitwise ops are
# int-only (SPEC §16.4), so bool operands never appear with & ^ |.
# NOTE: && / || return operand VALUES (JS-like), not bools — SPEC §4.5
# does not state return semantics (spec-ambiguous, pinned here).
#
# SPEC §15 level order (high -> low):
#   unary (- not ! ~) > * / % > + - > << >> > (== != < > <= >=) > & > ^ > |
#   > && , ||  (&& binds tighter than ||)

# --- unary vs multiplicative: (~2)*3 = -9, not ~(2*3) = -7
assert(~2 * 3 == -9)

# --- multiplicative vs additive
assert(10 + 5 * 2 == 20)
assert(10 - 5 * 2 == 0)
assert(100 / 10 * 5 == 50)

# --- additive vs shift (ANTI-C: + binds tighter than <<, SPEC places
#     加减 above 移位; C would give (1<<2)+3 = 7, ALang gives 1<<5 = 32)
assert(1 << 2 + 3 == 32)
assert(3 + 2 << 1 == 10)
assert(16 >> 1 + 1 == 4)

# --- shift vs comparison
assert(4 == 1 << 2)
assert(8 >> 1 == 4)

# --- comparison (== != < > <= >= same level, left-assoc)
assert(3 > 2 == true)
assert(10 - 5 + 3 == 8)

# --- comparison vs &: == binds TIGHTER, so a & (b == c) — a bool reaches &
#     which is a TypeError (pinned in test_prec_eq_vs_bitand.expected);
#     the parenthesized SPEC-consistent reading works:
assert((5 & 3) == 1)
assert((8 & 1 << 3) == 8)  # & lower than <<: 8 & (1<<3)

# --- & vs ^: (2&3)^1 = 3, not 2&(3^1) = 2
# (top-level &,^,| expressions are stored first: an inline `== 3` would be
# swallowed INTO the ^ operand, since comparisons bind tighter than &^|)
v = 2 & 3 ^ 1
assert(v == 3)

# --- ^ vs |: 1|(2^3) = 1, not (1|2)^3 = 0
v = 1 | 2 ^ 3
assert(v == 1)

# --- & vs &&: && lower -> (4&2)=0, 0&&6 short-circuits to false;
#     wrong parse 4 & (2&&6) = 4&6 = 4
v = 4 & 2 && 6
assert(v == false)

# --- | vs ||: | binds TIGHTER (&&,|| are the bottom level):
#     (0|2) || 4 -> 2 truthy -> short-circuit bool true;
#     wrong parse 0 | (2||4) = 0 | true would be a TypeError
v = 0 | 2 || 4
assert(v == true)

# NOTE (spec-ambiguous, pinned): && / || return values —
#   6 && 4 -> 4 (right operand), 0 && 9 -> false (short-circuit bool),
#   0 || 7 -> 7 (right operand), 3 || 7 -> true (short-circuit bool).
# SPEC §4.5 states only short-circuiting, not the result value.

# --- && vs ||: && binds tighter (true || (false && false))
assert((true || false && false) == true)
assert((false && false || true) == true)

# --- unary highest: not false && false -> (not false) && false = false
x = not false && false
assert(x == false)

# --- unary chains and left-assoc shift/arith chains
assert(not not true)
assert(!!true)
assert(~~7 == 7)
assert(- -5 == 5)
assert(--5 == 5)  # no '--' token (SPEC §4.7): two unary minuses
assert(1 << 2 << 3 == 32)
assert(100 / 10 / 5 == 2)
assert(10 - 5 - 3 == 2)
assert(20 % 7 % 4 == 2)

# --- unary vs member/call/index
a = [3, 1]
assert(-a.len == -2)
assert(~a[0] == -4)

# --- full-chain integration:
#     1 | 2 ^ 3 & 2 + 1 << 1 -> 2+1=3; 3<<1=6; 3&6=2; 2^2=0; 1|0 = 1
v = 1 | 2 ^ 3 & 2 + 1 << 1
assert(v == 1)

<: "precedence matrix PASS"
