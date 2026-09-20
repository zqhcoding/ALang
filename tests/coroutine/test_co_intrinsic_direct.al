#!al
# Test: co readLine() / co readRaw(1) / co input() DIRECT syntax
# Previously rejected with 'co cannot be used with intrinsic functions'

# Test 1: Direct co readLine() with feedInput
# Parallel runtime: feed BEFORE spawning so queued data satisfies the read
# without touching real stdin (harness stdin may be closed = immediate EOF).
feedInput("direct line")
cr = co readLine()
assert(cr.result == "direct line")

# Test 2: Direct co readRaw(1) with feedInput
feedInput("Z")
cr2 = co readRaw(1)
assert(cr2.result == "Z")

# Test 3: Multiple direct co readLine() in same scope
feedInput("first")
feedInput("second")
feedInput("third")
cr3a = co readLine()
cr3b = co readLine()
cr3c = co readLine()
# Parallel runtime: which reader consumes which line is scheduler-dependent;
# the FIFO guarantee is on the queue, not on reader identity.
import os
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
if parallelMode {
    ra = str(cr3a.result)
    rb = str(cr3b.result)
    rc = str(cr3c.result)
    all3 = ra + rb + rc
    assert(all3.find("first") >= 0 && all3.find("second") >= 0 && all3.find("third") >= 0,
           "three lines consumed across readers: " + all3)
} else {
    assert(cr3a.result == "first")
    assert(cr3b.result == "second")
    assert(cr3c.result == "third")
}

# Test 4: Non-I/O intrinsic in co (completes when .result accessed)
c4 = co chr(65)
assert(c4.result == "A")
assert(c4.done)

# Test 6: Direct co input() with feedInput
feedInput("input direct")
c6 = co input()
assert(c6.result == "input direct")

# Test 7: Direct co readLine() inside a wrapper function
function RunCoroReadLine() {
    feedInput("from wrapper")
    c = co readLine()
    result = c.result
    return result
}
assert(RunCoroReadLine() == "from wrapper")

# Test 8: Non-blocking co feedInput (intrinsic with void return)
c8 = co feedInput("test")
# Trigger scheduling via .result, then verify completion
r8 = c8.result
assert(c8.done)
assert(r8 == void)

<: readLine()  # Consume previous feedInput("test")

<: "Test 9: Direct co readLine() with feedInput inside a loop"
# Note: the historic busy-poll loop here depended on single-worker dispatch
# ordering; the ordered wait below drives the same contract in both modes.
c9 = co readLine()
feedInput("hello")
r9 = c9.result
<: %"c9.result: {r9}\nc9.done: {c9.done}\n"
assert(r9 == "hello")

# Test 5 (moved last): type() of coroutine handle; feedInput(void) marks the
# input stream closed (sticky EOF), so it must not poison earlier scenarios.
c5 = co readLine()
feedInput(void)
assert(type(c5).name == "coro")

<: "all direct intrinsic coroutine tests passed\n"
