#!al
# readRaw(1) raw-byte semantics over a piped stdin (stdin = .al.input file)
#
# Contract (post-fix, see A_LANG_SPECIFICATION string semantics): readRaw(1)
# returns EXACTLY one byte per call, never an empty string and never skipping
# bytes, even when the byte does not form valid UTF-8. A byte that does not
# begin a complete valid sequence counts as one (invalid) codepoint; ord()
# reports it as U+FFFD (65533) -- the bytes.decode(replace) policy. The raw
# byte is preserved in the string, so byte-level concatenation reconstructs
# the original stream exactly (see test_readraw_cjk_roundtrip.al).
#
# History: before the fix, ord() decoded truncated sequences by reading past
# the string buffer (undefined behavior: a lone 0xE4 reported ord 16384 --
# its lead nibble bits plus out-of-bounds garbage), and len() counted lone
# continuation bytes as ZERO codepoints, so readRaw(1) results could be
# empty strings and bytes vanished from the codepoint view.

expectedBytes = [65533, 65533, 65533, 104]

lengths = []
ords = []
while lengths.len < 8 {
    b = readRaw(1)
    if b == void {
        break
    }
    lengths.append(b.len)
    ords.append(ord(b))
}

s = ""
for i : range(lengths.len) {
    s = s + str(lengths[i]) + ","
}
<: "lengths=" + s

s = ""
for i : range(ords.len) {
    s = s + str(ords[i]) + ","
}
<: "ords=" + s

assert(lengths.len == 4, %"expected 4 reads, got {lengths.len}")
for i : range(4) {
    assert(lengths[i] == 1, %"read #{i}: readRaw(1) must return exactly one byte, got len={lengths[i]}")
    assert(ords[i] == expectedBytes[i], %"read #{i}: ord() must report U+FFFD for a lone invalid byte, got {ords[i]} expected {expectedBytes[i]}")
}
<: "OK"
