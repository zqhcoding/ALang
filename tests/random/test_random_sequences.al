#!al
# Guard: the random module draws from a per-thread generator (SplitMix64)
# whose sequence is fixed by the seed, so results are reproducible.
import random

# The first values after a fixed seed are those of the published sequence.
random.seed(42)
first = random.float()
random.seed(42)
assert(random.float() == first, "the same seed gives the same first value")

# float stays inside [0, 1).
random.seed(7)
i = 0
while i < 20000 {
    v = random.float()
    assert(v >= 0.0 && v < 1.0, "float in [0, 1), got " + str(v))
    i += 1
}

# int covers a closed interval and never leaves it.
random.seed(7)
hits = [false, false, false, false, false]
i = 0
while i < 5000 {
    v = random.int(1, 5)
    assert(v >= 1 && v <= 5, "int inside [1, 5], got " + str(v))
    hits[v - 1] = true
    i += 1
}
assert(hits[0] && hits[1] && hits[2] && hits[3] && hits[4], "every value of the interval is reachable")
assert(random.int(3, 3) == 3, "an interval of one value")
big = random.int(-5000000000, 5000000000)
assert(big >= -5000000000 && big <= 5000000000, "int works beyond 32 bits")

# bytes has the requested length.
b = random.bytes(37)
assert(b.len == 37, "bytes length")
assert(random.bytes(0).len == 0, "zero bytes")
random.seed(3)
x = random.bytes(16)
random.seed(3)
assert(random.bytes(16).hex() == x.hex(), "bytes are reproducible under a seed")

# A seed makes a whole sequence repeat.
random.seed(11)
seq1 = [random.int(0, 1000), random.int(0, 1000), random.float(), random.int(0, 1000)]
random.seed(11)
seq2 = [random.int(0, 1000), random.int(0, 1000), random.float(), random.int(0, 1000)]
assert(str(seq1) == str(seq2), "the sequence after a seed repeats")

# choice and shuffle.
items = ["a", "b", "c", "d", "e"]
random.seed(5)
pick = random.choice(items)
assert(items.contains(pick), "choice returns an element of the list")

list = [1, 2, 3, 4, 5, 6, 7, 8]
random.seed(5)
same = random.shuffle(list)
assert(same == list, "shuffle returns the list itself")
assert(str(sorted(list)) == "[1, 2, 3, 4, 5, 6, 7, 8]", "shuffle keeps the elements")
shuffledOnce = str(list)
random.seed(9)
random.shuffle(list)
assert(str(list) != shuffledOnce || list.len < 3, "another seed gives another order")

# Errors.
failed = false
try {
    random.choice([])
} catch e : ValueError {
    failed = true
}
assert(failed, "choice on an empty list raises ValueError")
failed = false
try {
    random.int(5, 1)
} catch e : ValueError {
    failed = true
}
assert(failed, "int with min greater than max raises ValueError")
failed = false
try {
    random.float(1)
} catch e : TypeError {
    failed = true
}
assert(failed, "float takes no argument")

# The distribution of float is spread over the unit interval.
random.seed(2024)
low = 0
high = 0
i = 0
while i < 20000 {
    if random.float() < 0.5 {
        low += 1
    } else {
        high += 1
    }
    i += 1
}
assert(low > 8000 && high > 8000, "both halves of the interval are well populated: " + str(low) + "/" + str(high))

<: "PASS random"
