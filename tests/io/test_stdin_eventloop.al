#!al
# Test: event loop can poll stdin (readLine from piped input)
# Companion file test_stdin_eventloop.al.input provides piped data.

function TestStdinReadLine() {
    s = readLine()
    if s == void || s == "" {
        <: "FAIL: readLine returned empty/void\n"
        return false
    }
    <: "stdin: " + s + "\n"
    return true
}

<: "=== Stdin EventLoop Test ===\n"
ok = TestStdinReadLine()
if ok {
    <: "=== PASS ===\n"
} else {
    exit(1)
}
