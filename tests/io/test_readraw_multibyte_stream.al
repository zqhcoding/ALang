#!al
# Mixed-width stream fidelity: ASCII, 3-byte CJK and a 4-byte emoji (F0 9F
# 98 80 = U+1F600) streamed byte-by-byte through readRaw(1) must deliver
# exactly one byte per call and reassemble into the original text. Covers
# the 4-byte sequence length class the old trial-and-error accumulation
# could not address explicitly.
#
# Input: "hi你好😀!" (13 bytes, 6 codepoints).

buf = ""
badLens = 0
reads = 0
while reads < 64 {
    b = readRaw(1)
    if b == void {
        break
    }
    if b.len != 1 {
        badLens = badLens + 1
    }
    buf = buf + b
    reads = reads + 1
}

<: "reads=" + str(reads) + "\n"
<: "badLens=" + str(badLens) + "\n"
<: "len=" + str(buf.len) + "\n"
<: "roundtrip=" + str(buf == "hi你好😀!") + "\n"

assert(reads == 13, %"expected 13 byte reads, got {reads}")
assert(badLens == 0, %"every readRaw(1) must deliver exactly one byte, {badLens} deviated")
assert(buf == "hi你好😀!", %"accumulated stream must equal the literal")
assert(buf.len == 6, %"codepoint view must be 6, got {buf.len}")
<: "OK\n"
