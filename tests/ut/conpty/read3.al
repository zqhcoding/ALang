#!al
# ConPTY guard: three separate readRaw(1) calls, each fed exactly one
# keystroke ('a','b','c') as its own console record. Each call must return
# its own key rather than pulling ahead into the next one.
function Read3() {
    a = readRaw(1)
    b = readRaw(1)
    c = readRaw(1)
    return a + "|" + b + "|" + c
}

c = co Read3()
out = c.result
if out == "a|b|c" {
    <: "READ3_OK"
} else {
    <: "READ3_BAD[" + out + "]"
    exit(1)
}
