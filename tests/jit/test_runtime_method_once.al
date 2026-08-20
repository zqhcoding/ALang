#!al
# A runtime method fallback must not repeat a successful side effect when the
# trace returns to the interpreter.

class Counter {
    value = 0
    function IncrementAndExpand(x) {
        value = value + 1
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
        return a
    }
}

counter = Counter()
i = 0
sum = 0
while i < 1500 {
    sum = sum + counter.IncrementAndExpand(i % 10)
    i = i + 1
}
assert(counter.value == 1500)
assert(sum == 186750)
<: counter.value
