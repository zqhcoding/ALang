#!al
# ConPTY guard for review #2 (readRaw(n>1) across entries): a coroutine calls
# readRaw(3) while the harness writes 'a','b','c' as separate console records
# with delays. The read must accumulate across the per-keystroke entries and
# return "abc" (not lose partial progress on each re-block).
function ReadRaw3Coro() {
    return readRaw(3)
}

c = co ReadRaw3Coro()
out = c.result
if out == "abc" {
    <: "READRAW3_OK"
} else {
    <: "READRAW3_BAD[" + out + "]"
    exit(1)
}
