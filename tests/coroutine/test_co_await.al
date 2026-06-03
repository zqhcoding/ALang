# Test: blocking wait via .result (Go-style: equivalent to <-ch)
# In Go, reading from a channel blocks until goroutine completes.
# In A-Lang, .result blocks until coroutine completes — same pattern.
# No explicit 'await' keyword needed.

function slow_task(n) {
    i = 0
    while i < n {
        i = i + 1
    }
    return n * 2
}

# Spawn two coroutines, then block on each result in order
c1 = co slow_task(50)
c2 = co slow_task(100)

# .result on c1 blocks: scheduler runs c1 (and c2) until c1 finishes
r1 = c1.result
# .result on c2 blocks: scheduler continues running c2 until it finishes
r2 = c2.result

<: r1 + r2