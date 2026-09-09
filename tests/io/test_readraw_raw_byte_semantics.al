#!al
# readRaw(1) raw-byte semantics over a piped stdin (stdin = .al.input file)
#
# Bug: when stdin is NOT a raw-mode tty, readRaw(1) violates its
# "read n raw bytes" contract for non-ASCII input:
#   1. UTF-8 CONTINUATION bytes come back as EMPTY strings (len 0) -- the
#      byte is consumed but never delivered. Feeding E4 BD A0 68 yields
#      lengths [1, 0, 0, 1] instead of [1, 1, 1, 1].
#   2. A raw invalid-UTF-8 single byte (a lone E4 start byte) yields a
#      string whose ord() is a garbage codepoint far beyond 0xFF (observed
#      16384 = 0x4000 for a lone 0xE4) instead of the byte value 228.
#
# Observed (binary built 2026-09-09):
#   input E4 BD A0 68 -> reads=4 lengths=1,0,0,1 ords=16384,1856,0,104
# Expected:
#   input E4 BD A0 68 -> reads=4 lengths=1,1,1,1 ords=228,189,160,104
#
# Real-world impact (freeloop REPL): the caller-side UTF-8 accumulator in
# tuiapp/tui/input.al relies on readRaw(1) returning each raw byte; empty
# continuations make CJK input degrade, and the garbage ord() crashed the
# debug-log helper's hex table (IndexError -> Monitor coroutine death ->
# silent REPL exit; fixed freeloop-side, but the VM contract remains broken).
# NOTE: over a raw-mode PTY the byte delivery works; only piped/redirected
# stdin is affected (freeloop probe: pty CJK input assembles correctly).

expectedBytes = [228, 189, 160, 104]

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
    assert(ords[i] == expectedBytes[i], %"read #{i}: ord() must recover the raw byte value, got {ords[i]} expected {expectedBytes[i]}")
}
<: "OK"
