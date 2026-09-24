#!al
# Decimal literals with leading zeros are a compile error: with the C
# strtol family's base-0 auto-detection they would silently parse as octal
# ("0123" -> 83), contradicting the spec (§2.1: decimal + 0x hex only).
# (int("017") string conversion follows its own strict contract - a leading
# "0" is decimal there, SPEC 18.6.)
x = 0123
<: x
