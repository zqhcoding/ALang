#!al
# Guard: two independent coroutines concurrently calling next() on ONE
# generator. The reentry gate must keep the values strictly partitioned -
# every yielded value is observed exactly once across all consumers (no
# duplicates, no skips). A contender arriving while the body runs is refused
# with ValueError (retried by the consumer) and an exhausted generator
# throws StopIteration. The consumers interleave through sleep boundaries so
# the race genuinely fires; the assertions count from the consumer side.
import time

collected = []

function gen() {
    i = 0
    while i < 60 {
        yield i
        i = i + 1
    }
}

g = gen()

function consumer(tag) {
    got = 0
    while got < 60 {
        v = void
        refused = false
        try {
            v = g.next()
        } catch e : ValueError {
            # Refused reentry while the other consumer's body runs: retry.
            refused = true
        } catch e : StopIteration {
            break
        }
        if refused {
            continue
        }
        collected.append(v)
        got += 1
        time.sleep(0.001)
    }
    return got
}

c1 = co consumer(1)
c2 = co consumer(2)
c1.wait(30000)
c2.wait(30000)

assert(collected.len > 0, "the consumers must collect the yielded values")
assert(collected.len <= 60, %"no value may be produced beyond the generator's range, got {collected.len}")
# Strict partition: sorted values must be 0..N-1 with no duplicates and no
# gaps - the loser of a next() race must never receive the winner's value.
sorted = collected.sort()
i = 1
while i < sorted.len {
    assert(sorted[i] == sorted[i - 1] + 1, %"values must be unique and contiguous, gap at {i}: {sorted[i - 1]} -> {sorted[i]}")
    i += 1
}
assert(sorted[0] == 0, %"the first consumed value must be 0, got: {sorted[0]}")

# Exhaustion: a further next() throws StopIteration.
threw = false
try {
    g.next()
} catch e : StopIteration {
    threw = true
}
assert(threw, "a further next() past exhaustion must throw StopIteration")

<: "PASS: concurrent generator next() values stay strictly partitioned"
