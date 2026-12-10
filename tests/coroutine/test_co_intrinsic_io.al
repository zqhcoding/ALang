#!al
# Test: readRaw/readLine/input/>:input in coroutine context (intrinsic I/O yielding)
#
# Design note: the main coroutine pre-feeds each slot BEFORE spawning the
# reader coroutine. A former feeder-pair pattern (a second coroutine feeding
# the same slot again) double-fed every slot under the current stdin queue
# semantics: the reader consumed the pre-fed bytes and the feeder's copy
# lingered at the queue head, poisoning the next reader (readLine accumulates
# until the newline, so the stale prefix corrupted its result). The
# coroutine-context feedInput path (a coroutine calling feedInput while other
# coroutines are live) is covered separately by test_co_input_prompt_once.al.

function ReaderRaw() {
    ch = readRaw(1)
    return ch
}

function ReaderLine() {
    return readLine()
}

function ReaderInput() {
    return input()
}

function ReaderStdinOp() {
    >:input
    return input
}

# Coroutine tests - each case tests intrinsic yielding via round-robin
# scheduling. Pre-feed ordering: the feed lands BEFORE the reader coroutine's
# first queue drain. With a closed real stdin (runner/SSH), the EOF marker
# can otherwise win the race against the reader and it would see kEof instead
# of the queued data. Coroutine park/wake sequencing is covered by the pty
# stdin-starvation scenarios.
feedInput("X")
c1 = co ReaderRaw()
assert(c1.result == "X")

feedInput("hello line\n")
c3 = co ReaderLine()
assert(c3.result == "hello line", "readLine strips the terminator, got " + str(c3.result))

feedInput("hello input")
c5 = co ReaderInput()
assert(c5.result == "hello input")

feedInput("\"hello op\"")
c7 = co ReaderStdinOp()
assert(c7.result == "hello op")

# Non-coroutine backward compat - traditional blocking behavior preserved
feedInput("raw")
assert(readRaw(3) == "raw")
feedInput("a line\n")
assert(readLine() == "a line", "readLine strips the terminator")
feedInput("input1")
assert(input() == "input1")
feedInput("\"op1\"")
>:opVal
assert(opVal == "op1")

<: "all intrinsic coroutine tests passed\n"
