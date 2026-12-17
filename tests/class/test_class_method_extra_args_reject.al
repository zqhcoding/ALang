#!al
# Method dispatch must reject extra positional arguments with a guiding
# TypeError instead of writing past the callee frame's vars array. The
# arg-binding loops in the positional method-call instructions sized the
# callee frame from its symbol pool and then copied argsSize entries, so a
# duck-typed call site passing more arguments than the receiver's method
# declares overflowed the frame's vars (ASan container-overflow abort on
# instrumented builds, silent stale-slot writes in release builds). Plain
# function calls (CallCode), the coroutine spawn paths, the generator
# builder and the kw-arg method path already rejected the mismatch; the
# positional method paths now match them.

class SmallSink {
    function DrawFrame(buf, ops, scale, w, h, lw, ink, paper, clip = 0) {
        return buf + ops + scale + w + h + lw + ink + paper + clip
    }
    function TwoArgs(x, y) {
        return x + y
    }
}

# Duck-typed call sites (the receiver is a plain parameter) are the shape
# that reaches the runtime with an arity mismatch the compiler cannot see.
function CallSinkEight(sink) {
    return sink.DrawFrame(1, 2, 3, 4, 5, 6, 7, 8)
}
function CallSinkTen(sink) {
    return sink.DrawFrame(1, 2, 3, 4, 5, 6, 7, 8, 9, 10)
}
function CallSinkEleven(sink) {
    return sink.DrawFrame(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11)
}
function CallTwoThree(sink) {
    return sink.TwoArgs(1, 2, 3)
}
# Receiver produced by a call expression: the immediate-name dispatch that
# reads its receiver off the operand stack.
function MakeSink() {
    return SmallSink()
}

class SubSink(SmallSink) {
    # Explicit parent call (BaseClass.method syntax) goes through its own
    # dispatch instruction with the same binding loop.
    function ParentTen() {
        return SmallSink.DrawFrame(1, 2, 3, 4, 5, 6, 7, 8, 9, 10)
    }
    function ParentEight() {
        return SmallSink.DrawFrame(1, 2, 3, 4, 5, 6, 7, 8)
    }
}

function ExpectError(fn, needle) {
    try {
        fn()
    } catch e {
        msg = e.message
        if msg.contains(needle) {
            return
        }
        assert(false, "unexpected error: " + msg)
    }
    assert(false, "expected an error containing: " + needle)
}

s = SmallSink()

# The valid shapes keep working (the default fills the omitted tail).
assert(s.DrawFrame(1, 2, 3, 4, 5, 6, 7, 8) == 36)
assert(CallSinkEight(s) == 36)
assert(MakeSink().DrawFrame(1, 2, 3, 4, 5, 6, 7, 8) == 36)
assert(s.TwoArgs(1, 2) == 3)
assert(SubSink().ParentEight() == 36)

# Extra positional args are rejected on every positional method path.
ExpectError(function() { CallSinkTen(s) }, "should not exceed parameters size(9)")
ExpectError(function() { CallSinkEleven(s) }, "should not exceed parameters size(9)")
ExpectError(function() { MakeSink().DrawFrame(1, 2, 3, 4, 5, 6, 7, 8, 9, 10) }, "should not exceed parameters size(9)")
ExpectError(function() { CallTwoThree(s) }, "should not exceed parameters size(2)")
ExpectError(function() { SubSink().ParentTen() }, "should not exceed parameters size(9)")

print("class_method_extra_args_reject ok")
