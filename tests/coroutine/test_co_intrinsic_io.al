#!al
# Test: readRaw/readLine/input/>:input in coroutine context (intrinsic I/O yielding)
# Uses feeder-pair pattern: one coroutine reads, another provides data via feedInput

function ReaderRaw() {
    ch = readRaw(1)
    return ch
}
function FeederRaw() {
    i = 0
    while i < 1000 { i = i + 1 }
    feedInput("X")
}

function ReaderLine() {
    return readLine()
}
function FeederLine() {
    i = 0
    while i < 1000 { i = i + 1 }
    feedInput("hello line\n")
}

function ReaderInput() {
    return input()
}
function FeederInput() {
    i = 0
    while i < 1000 { i = i + 1 }
    feedInput("\"hello input\"")
}

function ReaderStdinOp() {
    >:input
    return input
}
function FeederStdinOp() {
    i = 0
    while i < 1000 { i = i + 1 }
    feedInput("\"hello op\"")
}

# Coroutine tests — each pair tests intrinsic yielding via round-robin scheduling
c1 = co ReaderRaw()
c2 = co FeederRaw()
assert(c1.result == "X")

c3 = co ReaderLine()
c4 = co FeederLine()
assert(c3.result == "hello line\n")

c5 = co ReaderInput()
c6 = co FeederInput()
assert(c5.result == "hello input")

c7 = co ReaderStdinOp()
c8 = co FeederStdinOp()
assert(c7.result == "hello op")

# Non-coroutine backward compat — traditional blocking behavior preserved
feedInput("raw")
assert(readRaw(3) == "raw")
feedInput("a line\n")
assert(readLine() == "a line\n")
feedInput("\"input1\"")
assert(input() == "input1")
feedInput("\"op1\"")
>:opVal
assert(opVal == "op1")

<: "all intrinsic coroutine tests passed\n"
