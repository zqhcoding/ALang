#!al
# Positive pins: range() forms per SPEC 5.2.3 / 18.6.
# - 1/2/3-arg forms, half-open interval
# - negative step
# - step=0 -> ValueError
# - empty ranges
# - range result is a real list (storable, re-iterable)

r1 = range(5)
assert(str(r1) == "[0, 1, 2, 3, 4]", "range(5) -> 0..4, got " + str(r1))
assert(r1.len == 5, "range(5).len == 5")

r2 = range(2, 5)
assert(str(r2) == "[2, 3, 4]", "range(2,5) -> 2..4, got " + str(r2))

r3 = range(0, 10, 2)
assert(str(r3) == "[0, 2, 4, 6, 8]", "range(0,10,2) step form, got " + str(r3))

r4 = range(5, 0, -1)
assert(str(r4) == "[5, 4, 3, 2, 1]", "negative step, got " + str(r4))

# container == is identity comparison per SPEC 4.5 ("objects compare by
# pointer equality"), so element-wise equality is checked manually
same = true
r1b = range(5)
for idx : range(5) {
    if (r1[idx] != r1b[idx]) {
        same = false
    }
}
assert(same, "two range(5) lists agree element-wise")

assert(range(-3).len == 0, "range(negative) is empty")
assert(range(0).len == 0, "range(0) is empty")
assert(range(3, 3).len == 0, "empty interval s==e")

caught = false
try {
    bad = range(0, 10, 0)
} catch e {
    caught = true
    assert(type(e).name == "ValueError", "step=0 must raise ValueError, got " + type(e).name)
    assert(e.message == "range() step cannot be zero", "step=0 message, got: " + e.message)
}
assert(caught, "range(0,10,0) must raise")

# stored range list is re-iterable and independent of later calls
nums = range(0, 5)
total = 0
for v : nums {
    total += v
}
assert(total == 10, "stored range list sums to 10, got " + str(total))
assert(nums.len == 5, "stored range list unchanged after iteration")

<: "PASS: range forms"
