#!al
# JIT: calling a method with >15 instructions cannot be inlined; the
# recorder falls back to IR_CALL_METHOD_RUNTIME, which executes the method
# via CallFunctionAndReturn and side-exits to the loop start on completion
# (evicting the trace). Loop must still produce correct results.

class Calc {
    base = 10
    function BigMethod(x) {
        # >15 instructions -> exceeds the inline whitelist (<=15)
        a = x + 1
        a = a + 2
        a = a + 3
        a = a + 4
        a = a + 5
        a = a + 6
        a = a + 7
        a = a + 8
        a = a + 9
        a = a + 10
        a = a + 11
        a = a + 12
        a = a + 13
        a = a + 14
        a = a + 15
        return a + base
    }
}

c = Calc()
n = 1500 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + c.BigMethod(i % 10)
    i = i + 1
}
# BigMethod(k) = k + (1+2+...+15) + 10 = k + 120 + 10 = k + 130
expected = 0
k = 0
while k < 1500 {
    expected = expected + (k % 10) + 130
    k = k + 1
}
assert(sum == expected)
<: sum