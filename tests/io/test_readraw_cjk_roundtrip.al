#!al
# Byte-exact round-trip: readRaw(1) over piped raw bytes (E4 BD A0 68 =
# "你h"), accumulated by plain string concatenation, must reconstruct the
# same text a literal "你h" produces. Concat is byte-level and the stored
# bytes are the original ones, so the complete valid sequence decodes back
# to U+4F60 even though each partial prefix looked like invalid bytes.
#
# Before the fix this failed two ways: lone continuation bytes came back as
# empty strings (byte loss), and the accumulated string never compared equal
# to the literal.

buf = ""
reads = 0
while reads < 16 {
    b = readRaw(1)
    if b == void {
        break
    }
    buf = buf + b
    reads = reads + 1
}

<: "reads=" + str(reads) + "\n"
<: "len=" + str(buf.len) + "\n"
<: "roundtrip=" + str(buf == "你h") + "\n"
<: "ord=" + str(ord(buf)) + "\n"

assert(reads == 4, %"expected 4 single-byte reads, got {reads}")
assert(buf == "你h", %"accumulated stream must equal the literal, got len={buf.len}")
assert(buf.len == 2, %"codepoint view must be 2 (你 + h), got {buf.len}")
assert(ord(buf) == 20320, %"ord of the accumulated string must be U+4F60, got {ord(buf)}")
<: "OK\n"
