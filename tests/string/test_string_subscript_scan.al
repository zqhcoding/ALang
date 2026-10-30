#!al
# Sequential string subscript over a long mixed-ASCII/UTF-8 string used to
# be quadratic: every s[i] recomputed the codepoint-to-byte mapping from
# the start of the string, so a `while i < s.len { ... s[i] ... }` scan
# cost O(n^2). String accessors now cache the last subscript anchor, making
# a forward scan O(n) in total. This test scans a 200k-codepoint string
# (mixed ASCII and 3-byte characters) and asserts the loop completes in
# bounded wall time. The ceiling must clear every supported build
# multiplier while staying far below the quadratic cost at this size
# (~4 minutes even on a release binary), so the verdict separates the
# linear implementation from the regression on every build: a release
# scan runs well under 1 s, the ASan-instrumented scan ~7 s.
# Self-contained: stdlib only.

import time

# 100k units of "x" (1 byte) + 100k of a 3-byte CJK character = 200k
# codepoints, deliberately interleaved so the scan repeatedly crosses
# multi-byte chars.
parts = []
for i : range(2000) {
    chunk = ""
    for j : range(50) { chunk = chunk + "x" }
    for j : range(50) { chunk = chunk + chr(27700) }
    parts.append(chunk)
}
s = parts.join("")
parts = []
assert(s.len == 200000, "string built with 200k codepoints")
assert(s.byteLen == 400000, "string has 400k bytes")

# Forward scan touching every codepoint (the shape the quadratic build
# degraded on), timed as 8 equal segments. The verdict is the SEGMENT-RATE
# ratio (slowest/fastest segment), not an absolute wall clock: a load spike
# (mode-round scheduler load, forensics, co-tenant builds) inflates every
# segment roughly equally, while the quadratic regression this test guards
# grows segment cost linearly with position (~15x from first to last of 8
# segments). The 8x ratio keeps ~2x headroom over the jitter band and far
# below the quadratic signature; a 60s total backstop catches a hang.
segMs = []
sumLen = 0
seg = 0
while seg < 8 {
    t0 = time.timeMs()
    i = seg * 25000
    end = i + 25000
    while i < end {
        sumLen = sumLen + s[i].len
        i = i + 1
    }
    segMs.append(time.timeMs() - t0)
    seg = seg + 1
}
elapsed = 0
for v : segMs { elapsed = elapsed + v }
minSeg = segMs[0]
maxSeg = segMs[0]
for v : segMs {
    if v < minSeg { minSeg = v }
    if v > maxSeg { maxSeg = v }
}

assert(sumLen == 200000, "every s[i] returned exactly one codepoint")
assert(s[0] == "x", "first char")
assert(s[49] == "x", "last ASCII char of the first group")
assert(s[50] == chr(27700), "first multi-byte char")
assert(s[199999] == chr(27700), "last char")
# Segment floors: 25k codepoints take >0 ms even on release (int division
# safety below requires a nonzero min); the ceiling backstop bounds a hang.
assert(elapsed < 60000, "forward scan completed (took " + str(elapsed) + " ms)")
if minSeg < 1 {
    minSeg = 1
}
ratio = maxSeg / minSeg
assert(ratio < 8, "forward scan is linear (segment rate ratio " + str(ratio) +
    ", segments " + str(segMs) + ")")

# A short backward+forward mix still returns correct values after the
# cache anchor is deep into the string.
assert(s[0] == "x", "random access after cached anchor (index 0)")
assert(s[100050] == chr(27700), "random access after cached anchor (mid)")
assert(s[100049] == "x", "random access after cached anchor (before mid)")

<: "PASS"
