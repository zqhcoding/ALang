#!al
# JIT callee-skip: void method calls whose bodies contain shapes the old
# opcode-pattern skip counter mis-tracked. The frame-depth skip must resume
# recording exactly when the callee frame returns, for:
#   - void methods (no Return terminator consumed by the counter)
#   - methods containing native intrinsic calls (len/str — the old counter
#     incremented on Inst_CallIntrin which never emits a Return)
#   - methods calling plain functions (frame-pushing DoCall)
#
# Final-state asserts make a mis-tracked trace fail loudly (a swallowed or
# duplicated caller instruction corrupts the counters below).
# The .jitoff marker runs this test a second time with --jit=disable.

class Counter {
    total = 0

    function Add(n) {
        # Intrinsic call inside the callee body (len of a fixed string).
        w = len("abcd")
        self.total = self.total + n * w
    }

    function AddViaHelper(n) {
        # Plain function call inside the callee body.
        inc = Double(n)
        self.total = self.total + inc
    }

    function Touch() {
        # Void method, result discarded by the caller.
        self.total = self.total + 1
    }
}

function Double(x) {
    return x * 2
}

c = Counter()
i = 0 : int
while i < 2000 {
    c.Add(3)
    i = i + 1
}
assert(c.total == 2000 * 3 * 4)
assert(i == 2000)

c2 = Counter()
j = 0 : int
while j < 1500 {
    c2.AddViaHelper(5)
    j = j + 1
}
assert(c2.total == 1500 * 10)

c3 = Counter()
k = 0 : int
while k < 1500 {
    c3.Touch()
    x = c3.Touch()
    k = k + 1
}
assert(c3.total == 3000)

<: "void call skip tests passed"
