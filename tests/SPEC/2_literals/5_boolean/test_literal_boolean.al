#!al

# §2.5: boolean literals

t = true
f = false

assert(t)
<: "PASS: true literal\n"

assert(!f)
<: "PASS: false literal\n"

# not operator on booleans
assert(!not true)
<: "PASS: not true == false\n"
