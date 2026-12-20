#!al
# Guard: an integer literal beyond int64 range is a compile error. The old
# uint64 fallback reinterpreted the bits as two's complement, silently turning
# 9223372036854775808 into INT64_MIN. The negated spelling is the one admitted
# form (pinned positive in test_numeric_literals.al).
x = 9223372036854775808
<: "unreachable"
