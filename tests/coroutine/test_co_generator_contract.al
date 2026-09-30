# Generator contract pins (SPEC 13.9.1): exhaustion, terminal rethrow,
# static generator detection, parameter/this binding, iteration integration,
# blocking bodies, nested next, bare-yield co-block. Excluded (known
# defects, see reviews/issues/): type().name of a generator object, and the
# exception class of the repeat next() after a body fault.
function G1() {
    yield 1
    return "ret99"
}
function G3() {
    yield 1
    yield 2
}

# exhaustion message carries the return value; repeat stays StopIteration
g1 = G1()
assert(g1.next() == 1, "first next")
try {
    g1.next()
    assert(false, "exhausted generator must throw")
} catch e {
    assert(type(e).name == "StopIteration", "exhaustion class: " + type(e).name)
    assert(e.message == "generator exhausted; return value: ret99", "return value in message: " + e.message)
}
try {
    g1.next()
    assert(false, "repeat exhaustion must throw")
} catch e {
    assert(type(e).name == "StopIteration", "repeat exhaustion class")
}

# exception inside the body propagates from next() and terminates the generator
function G2() {
    yield 1
    throw Exception("gen-boom")
}
g2 = G2()
g2.next()
try {
    g2.next()
    assert(false, "body exception must propagate")
} catch e {
    assert(type(e).name == "Exception", "body exception class: " + type(e).name)
    assert(e.message == "gen-boom", "body exception message")
}
# repeat next() after the fault keeps the original class and message
# (SPEC 13.9.1 "subsequent next() throws the same exception"; unified by
# the generator terminal-fault fix, see reviews/issues/)
try {
    g2.next()
    assert(false, "repeat next after fault must throw")
} catch e {
    assert(type(e).name == "Exception", "repeat fault class: " + type(e).name)
    assert(e.message == "gen-boom", "repeat fault message: " + e.message)
}

# mixed bare yield + valued yield: statically a generator; the bare yield
# stays a cooperative yield inside the body (transparent to next())
function G4() {
    yield
    yield 5
}
g4 = G4()
assert(g4.next() == 5, "bare yield is transparent inside a generator")

# a bare-yield-only function called normally is a plain function
function G5() {
    yield
    return 7
}
assert(G5() == 7, "bare-yield function called normally")

# co on a generator is rejected
try {
    co G4()
    assert(false, "co on a generator must be rejected")
} catch e {
    assert(type(e).name == "TypeError", "co generator: " + type(e).name)
}

# parameters bind before the first next()
function G7(a, b) {
    yield a + b
}
assert(G7(2, 3).next() == 5, "parameter prebinding")

# method generator keeps this binding
class Box {
    function Make(n) {
        for i : range(n) {
            yield this.base + i
        }
    }
}
bx = Box()
bx.base = 100
gm = bx.Make(3)
assert(gm.next() == 100 && gm.next() == 101 && gm.next() == 102, "method generator this")

# iter() view + for-in + combinators via iter()
g9 = G1()
it = g9.iter()
assert(it.next() == 1, "iter view drives the generator")
s = 0
for v : G3() {
    s = s + v
}
assert(s == 3, "for-in over generator")
doubled = []
for v : map(function(x) { return x * 10 }, iter(G3())) {
    doubled.append(v)
}
assert(doubled.len == 2 && doubled[1] == 20, "map over generator")
cnt = 0
for p : enumerate(iter(G3())) {
    assert(p[0] == cnt, "enumerate index")
    cnt = cnt + 1
}
assert(cnt == 2, "enumerate count")

# blocking body: next() pumps the event loop until the yield point
import time
function G10() {
    time.sleep(0.03)
    yield "after-sleep"
    time.sleep(0.03)
    yield "done-sleep"
}
g10 = G10()
assert(g10.next() == "after-sleep" && g10.next() == "done-sleep", "blocking generator body")

# for-in with break abandons the generator
gb = G3()
cnt2 = 0
for v : gb {
    cnt2 = cnt2 + 1
    if cnt2 == 1 {
        break
    }
}
assert(cnt2 == 1, "break exits generator loop")

# nested next(): a generator driving another generator
function Inner() {
    yield "i1"
    yield "i2"
}
function Outer() {
    ig = Inner()
    yield ig.next()
    yield ig.next()
}
og = Outer()
assert(og.next() == "i1" && og.next() == "i2", "nested next")

# bare yield inside a co block stays a cooperative yield (block is a coroutine)
h = co {
    yield
    return "block-done"
}
assert(h.wait(3000) == "block-done", "co-block with bare yield")

<: "PASS audit generator"
