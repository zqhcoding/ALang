# Generators: `yield expr` marks the function a generator; calling it returns
# a generator object consumed via next()/for-in/iter() (SPEC 13.9).
import time

function CountTo(n) {
    for i : range(n) {
        yield i
    }
    return "done"
}

# next() advances step by step
g = CountTo(3)
assert(g.next() == 0, "first next should yield 0")
assert(g.next() == 1, "second next should yield 1")
assert(g.next() == 2, "third next should yield 2")

# Exhaustion throws StopIteration; the return value rides on the message
exhausted = false
try {
    g.next()
} catch e {
    exhausted = true
    assert(type(e).name == "StopIteration", "exhaustion class: " + type(e).name)
    assert(str(e).contains("done"), "StopIteration should carry the return value: " + str(e))
}
assert(exhausted, "next() past the end must throw StopIteration")

# Repeated exhaustion keeps throwing StopIteration
try {
    g.next()
    assert(false, "second exhaustion must throw")
} catch e {
    assert(type(e).name == "StopIteration", "repeated exhaustion class")
}

# for-in consumes the generator object directly
sum = 0
for v : CountTo(5) {
    sum = sum + v
}
assert(sum == 10, "for-in over generator sum: " + str(sum))

# for-in via iter() also works (map/filter/zip/enumerate route through it)
sum = 0
for v : iter(CountTo(4)) {
    sum = sum + v
}
assert(sum == 6, "for-in over iter(gen) sum: " + str(sum))

# next() intrinsic on the generator object
g2 = CountTo(2)
assert(next(g2) == 0, "intrinsic next() first value")
assert(next(g2) == 1, "intrinsic next() second value")

# map/filter/zip/enumerate accept generators through iter()
doubled = []
for v : map(function(x) { return x * 2 }, iter(CountTo(4))) {
    doubled.append(v)
}
assert(doubled.len == 4 && doubled[0] == 0 && doubled[3] == 6, "map over generator: " + str(doubled))

evens = []
for v : filter(function(x) { return x % 2 == 0 }, iter(CountTo(5))) {
    evens.append(v)
}
assert(evens.len == 3 && evens[2] == 4, "filter over generator: " + str(evens))

pairs = []
for p : enumerate(iter(CountTo(3))) {
    pairs.append(p)
}
assert(pairs.len == 3 && pairs[0][0] == 0 && pairs[0][1] == 0 && pairs[2][0] == 2 && pairs[2][1] == 2,
       "enumerate over generator: " + str(pairs))

# Generator function parameters are bound at call time
function StepFrom(start) {
    yield start
    yield start + 1
}
gs = StepFrom(100)
assert(gs.next() == 100, "generator parameter binding")
assert(gs.next() == 101, "generator parameter binding 2")

# Generator methods: this-bound bodies
class Producer {
    function Items(n) {
        for i : range(n) {
            yield i * 10
        }
    }
}
p = Producer()
gm = p.Items(3)
assert(gm.next() == 0, "generator method first")
assert(gm.next() == 10, "generator method second")
assert(gm.next() == 20, "generator method third")

# Exceptions inside the body propagate from next()
function Boom() {
    yield 1
    throw Exception("boom-gen")
}
gboom = Boom()
assert(gboom.next() == 1, "yield before the throw")
boomCaught = false
try {
    gboom.next()
} catch e {
    boomCaught = true
    assert(type(e).name == "Exception", "body exception class: " + type(e).name)
}
assert(boomCaught, "body exception must propagate from next()")

# co cannot start a generator
coRejected = false
try {
    co CountTo(3)
} catch e {
    coRejected = true
    assert(type(e).name == "TypeError", "co rejection class: " + type(e).name)
}
assert(coRejected, "co on a generator must be rejected")

# Bare `yield` keeps the pure coroutine semantics: the function runs directly
function CoopYield() {
    yield
    return 42
}
assert(CoopYield() == 42, "bare yield stays a coroutine yield, not a generator")

# Generator body may block on I/O: next() drives through the event loop
function SlowDots() {
    for i : range(3) {
        time.sleep(0.02)
        yield i
    }
    return "slow-done"
}
slow = SlowDots()
assert(slow.next() == 0, "blocking body first step")
assert(slow.next() == 1, "blocking body second step")
assert(slow.next() == 2, "blocking body third step")
try {
    slow.next()
    assert(false, "blocking body exhaustion must throw")
} catch e {
    assert(type(e).name == "StopIteration", "blocking body exhaustion class")
    assert(str(e).contains("slow-done"), "blocking body return value carried")
}

print("PASS: generator next/for-in/iter/intrinsics/methods/co-rejection/blocking")
