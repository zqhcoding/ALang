#!al
# Deterministic interpretation of raw invalid bytes: input E4 BD (a
# TRUNCATED 3-byte sequence) read one byte at a time. Both bytes are
# reported as one codepoint each with ord() == U+FFFD (65533) -- stable and
# free of out-of-bounds reads -- while the strings themselves stay
# byte-distinct (the raw bytes are preserved, not collapsed into a shared
# replacement object).
#
# Before the fix: ord(E4) leaked 16384 (lead nibble bits + out-of-bounds
# garbage), ord(BD) leaked 1856, and len(BD) was 0 (byte vanished from the
# codepoint view).

r1 = readRaw(1)
r2 = readRaw(1)
r3 = readRaw(1)

<: "r1len=" + str(r1.len) + "\n"
<: "r1ord=" + str(ord(r1)) + "\n"
<: "r2len=" + str(r2.len) + "\n"
<: "r2ord=" + str(ord(r2)) + "\n"
<: "eofVoid=" + str(r3 == void) + "\n"
<: "distinct=" + str(r1 != r2) + "\n"

assert(r1.len == 1, %"lone 0xE4 must be one codepoint, got len={r1.len}")
assert(ord(r1) == 65533, %"lone 0xE4 must report U+FFFD, got {ord(r1)}")
assert(r2.len == 1, %"lone 0xBD must be one codepoint, got len={r2.len}")
assert(ord(r2) == 65533, %"lone 0xBD must report U+FFFD, got {ord(r2)}")
assert(r3 == void, %"input exhausted after 2 bytes")
assert(r1 != r2, %"the two raw bytes are distinct strings even though both ord() as U+FFFD")
<: "OK\n"
