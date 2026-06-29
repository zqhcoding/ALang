#!al
# Test: co readLine() / co readRaw(1) / co input() DIRECT syntax
# Previously rejected with 'co cannot be used with intrinsic functions'

# Test 1: Direct co readLine() with feedInput
cr = co readLine()
feedInput("direct line")
assert(cr.result == "direct line")

# Test 2: Direct co readRaw(1) with feedInput
cr2 = co readRaw(1)
feedInput("Z")
assert(cr2.result == "Z")

# Test 3: Multiple direct co readLine() in same scope
cr3a = co readLine()
cr3b = co readLine()
cr3c = co readLine()
feedInput("first")
feedInput("second")
feedInput("third")
assert(cr3a.result == "first")
assert(cr3b.result == "second")
assert(cr3c.result == "third")

# Test 4: Non-I/O intrinsic in co (completes when .result accessed)
c4 = co chr(65)
assert(c4.result == "A")
assert(c4.done)

# Test 5: type() of coroutine handle
c5 = co readLine()
feedInput("")
assert(type(c5).name == "coro")

# Test 6: Direct co input() with feedInput
c6 = co input()
feedInput("\"input direct\"")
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
c9 = co readLine()
feedInput("hello")
while true {
    if c9.done {
        <: %"c9.result: {c9.result}\nc9.done: {c9.done}\n"
        assert(c9.result == "hello")
        break
    }
    <: "not done by now\n"
}

<: "all direct intrinsic coroutine tests passed\n"
