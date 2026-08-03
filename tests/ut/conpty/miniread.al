#!al
# ConPTY guard: record/pipe byte ordering. The harness writes 'h' and 'i'
# (converted by the pseudo-console into KEY_EVENT records) and then '\r'
# (handed through the input pipe). Three readRaw(1) calls, run in a coroutine
# so the VM's pump drains CONIN$ records before the piped Enter byte, must
# yield "hi\r" in order.
function ReadAll() {
    a = readRaw(1)
    b = readRaw(1)
    c = readRaw(1)
    return a + b + c
}

c = co ReadAll()
out = c.result
if out == "hi\r" {
    <: "MINIREAD_OK"
} else {
    <: "MINIREAD_BAD[" + out + "]"
    exit(1)
}
