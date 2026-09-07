#!al
# Float literals with leading zeros are a compile error too (SPEC §2.1,
# decimal literals have no octal form). The int-path check existed; float and
# exponent forms bypassed it ("007e5" silently parsed as 7e5, "00.5" as 0.5).
x = 007e5
<: x
