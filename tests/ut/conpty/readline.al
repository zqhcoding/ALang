#!al
# ConPTY guard for review #1 (readLine re-blocking): a coroutine calls
# readLine() while the harness writes 'h' and 'i' with no terminator, then
# '\r' 400ms later. readLine must BLOCK on the unterminated keystroke
# fragments (not return "hi" prematurely) and only complete with "hi\r" once
# the Enter byte arrives.
function ReadLineCoro() {
    return readLine()
}

c = co ReadLineCoro()
line = c.result
if line == "hi\r" {
    <: "READLINE_OK"
} else {
    <: "READLINE_BAD[" + line + "]"
    exit(1)
}
