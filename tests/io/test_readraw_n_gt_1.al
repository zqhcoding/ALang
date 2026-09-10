#!al
# readRaw(n>1) multi-byte reads: readRaw(3) over a 6-byte CJK stream
# ("你好") must return the complete first codepoint (len 1, ord U+4F60),
# and a following readRaw(6) over the remaining 3 bytes must return "好"
# (partial tail is final, not an error). A final read past EOF returns void.

r3 = readRaw(3)
<: "r3len=" + str(r3.len) + "\n"
<: "r3eq=" + str(r3 == "你") + "\n"
<: "r3ord=" + str(ord(r3)) + "\n"

r6 = readRaw(6)
<: "r6len=" + str(r6.len) + "\n"
<: "r6eq=" + str(r6 == "好") + "\n"

rEOF = readRaw(6)
<: "eofVoid=" + str(rEOF == void) + "\n"

assert(r3.len == 1, %"readRaw(3) of E4 BD A0 must yield one codepoint, got len={r3.len}")
assert(r3 == "你", %"readRaw(3) must return the complete codepoint 你")
assert(ord(r3) == 20320, %"ord must be U+4F60, got {ord(r3)}")
assert(r6 == "好", %"the 3-byte tail must decode to 好")
assert(rEOF == void, %"a read past EOF must return void")
<: "OK\n"
