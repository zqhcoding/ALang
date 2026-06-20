# Chain: multiple augmented assignments
val = 100
val += 10
assert(val == 110)
val -= 5
assert(val == 105)
val *= 2
assert(val == 210)
val /= 10
assert(val == 21.0)
<: "PASS: §4.6.3 chained augmented assignment\n"
