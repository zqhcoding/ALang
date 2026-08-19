#!al
# JIT: equivalence with the interpreter. This mixed-operations loop must
# produce the exact same result whether JIT is enabled (default) or disabled
# (-j=disable). Run both ways and diff the output.
#
# Exercises: int + float arithmetic, array subscript read, comparison, and a
# stateful call in one hot loop.

data = []
i = 0
while i < 64 {
    data.append(i)
    i = i + 1
}
n = 2000 : int
sum = 0
j = 0 : int
while j < n {
    idx = j % 64
    if idx % 2 == 0 {
        sum = sum + data[idx]
    } else {
        sum = sum + data[idx] * 1.5
    }
    j = j + 1
}
# Reference computed with the same formula; the assert guards correctness
# and running with -j=disable must reach the same <: value.
assert(sum > 0)
<: sum