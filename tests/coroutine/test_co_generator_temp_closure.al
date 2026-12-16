#!al
# Generators built from temporary closures: the suspended frame borrows the
# closure's upvalue array, so the closure must stay anchored for the
# generator's whole life even after the call popped the last operand-stack
# reference. Covers the anchor contract plus the keyword-call and self-call
# forms: a keyword call to a generator once underflowed the operand stack
# (the generator branch popped a func slot that keyword dispatch had already
# popped), and a generator self-call once ran the body inline on the reused
# frame instead of building a fresh generator object.

function Churn(n) {
    x = 7
    i = 0
    while i < n {
        h = function() { return x }
        h()
        i += 1
    }
    return n
}

function MakeGen() {
    x = 100
    f = function() { yield x }
    return f()
}

function H(a) {
    yield a
    return "end"
}

function G(n) {
    yield n
    if n > 0 {
        return G(n - 1)
    }
    return "done"
}

# 1. Temporary closure generator survives unrelated frame churn between
# creation and the first step (the churn reuses the frame slots that held
# the closure and reallocates same-size upvalue arrays).
g = MakeGen()
Churn(20000)
v = g.next()
assert(v == 100, "temporary generator closure must stay anchored, got " + str(v))

# 2. Keyword call form binds the argument and leaves the stack balanced
# (a misplaced extra pop shifted every later slot).
gh = H(a = 5)
assert(gh.next() == 5, "keyword generator call must bind the argument")
k = 9
assert(k == 9, "operand stack must stay balanced after a keyword generator call")

# 3. Self-call builds a fresh generator object (the outer generator's return
# value), it never runs the body inline on the reused frame.
gs = G(1)
assert(gs.next() == 1, "recursive generator first yield")
try {
    gs.next()
    assert(false, "generator self-call must return a fresh generator object, not run inline")
} catch e {
    assert(type(e).name == "StopIteration", "expected StopIteration, got " + type(e).name)
    assert(str(e).contains("generator"), "return value must be the inner generator object: " + str(e))
}

print("generator temp-closure anchor guard complete")
