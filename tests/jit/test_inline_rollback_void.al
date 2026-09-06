#!al
# Inlining rollback inside JIT traces: void methods that FAIL inlining partway
# (the body contains a shape the inliner whitelist rejects, here an intrinsic
# call) must roll back cleanly and go through the runtime-call fallback — no
# partial IR from the failed attempt may leak into the trace.
# The .jitoff marker runs this test a second time with --jit=disable.

class Store {
    data = 0
    log = ""

    function Put(n) {
        # len() makes the body non-inlinable; the first instructions (attr
        # loads/stores) still exercise the partial-inline rollback path.
        w = len("xy")
        self.data = self.data + n * w
        self.log = self.log + "."
    }
}

s = Store()
i = 0 : int
while i < 3000 {
    s.Put(3)
    i = i + 1
}
assert(s.data == 18000)
# log accumulates one dot per iteration (3000 total), and stays a string.
assert(len(s.log) == 3000)
assert(i == 3000)

# Interleave an inlinable store with a rollback store in one loop.
class Mixed {
    fast = 0
    slow = 0

    function PutFast(v) {
        self.fast = v
    }

    function PutSlow(v) {
        w = len("abc")
        self.slow = self.slow + v * w
    }
}

mx = Mixed()
j = 0 : int
while j < 2500 {
    mx.PutFast(j)
    mx.PutSlow(2)
    j = j + 1
}
assert(mx.fast == 2499)
assert(mx.slow == 15000)

<: "inline rollback tests passed"
