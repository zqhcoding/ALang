#!al
# feedInput path fidelity (no .input file): feedInput("...") pushes the
# string's UTF-8 bytes into the input queue; readRaw(1) must slice them back
# byte-by-byte so the accumulated stream round-trips. Covers CJK (3-byte
# sequences) and a 4-byte emoji read back to back, with ONE empty feedInput
# entry at the END as the EOF sentinel (an empty queue entry is never
# consumed by readRaw, so it must be the last thing fed: a stale sentinel
# parked at the queue head would make every later readRaw return void and
# silently swallow subsequently fed input).
#
# NOTE the accumulation loop must be EOF/counter-driven, NEVER
# "while buf.len < N": a partial multi-byte sequence counts each raw byte as
# one (invalid) codepoint, so buf.len reaches N early and truncates the
# stream. Completeness is judged by comparing against the expected literal
# afterwards -- exactly the reason the REPL's assembler is lead-byte-length
# driven (Utf8SeqLen) instead of codepoint-count driven.

feedInput("你好")
feedInput("😀")
feedInput("Q1")
feedInput("Q2")
feedInput(void)

# Three-phase consumption: each phase reads EXACTLY its own byte budget
# (6 + 4 + 4), so the per-phase contents and the feedInput FIFO order are
# pinned independently.
buf = ""
reads = 0
while reads < 6 {
    b = readRaw(1)
    if b == void {
        break
    }
    buf = buf + b
    reads = reads + 1
}

buf2 = ""
reads = 0
while reads < 4 {
    b = readRaw(1)
    if b == void {
        break
    }
    buf2 = buf2 + b
    reads = reads + 1
}

buf3 = ""
reads = 0
while reads < 4 {
    b = readRaw(1)
    if b == void {
        break
    }
    buf3 = buf3 + b
    reads = reads + 1
}

<: "len=" + str(buf.len) + "\n"
<: "eq1=" + str(buf == "你好") + "\n"
<: "len2=" + str(buf2.len) + "\n"
<: "eq2=" + str(buf2 == "😀") + "\n"
<: "len3=" + str(buf3.len) + "\n"
<: "eq3=" + str(buf3 == "Q1Q2") + "\n"

assert(buf == "你好", %"feedInput bytes must round-trip through readRaw(1)")
assert(buf.len == 2, %"codepoint view must be 2, got {buf.len}")
assert(buf2 == "😀", %"4-byte emoji must round-trip through readRaw(1)")
assert(buf2.len == 1, %"emoji codepoint view must be 1, got {buf2.len}")
assert(buf3 == "Q1Q2", %"multiple feedInput entries must arrive in feed order, got {buf3}")
<: "OK\n"
