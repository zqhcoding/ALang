# Test: multiple coroutines running concurrently (round-robin interleaving)
function slow_add(a, b, steps) {
    i = 0
    while i < steps {
        i = i + 1
    }
    return a + b
}

c1 = co slow_add(1, 2, 200)
c2 = co slow_add(10, 20, 200)
c3 = co slow_add(100, 200, 200)

# Accessing .result on c1 runs all coroutines via round-robin
<: c1.result
<: " "
<: c2.done
<: " "
<: c3.done