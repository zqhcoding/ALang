#!al

# §2.5: boolean literals

t = true
f = false

assert(t == true)
<: "PASS: true literal\n"

assert(f == false)
<: "PASS: false literal\n"

# not operator on booleans
assert(not true == false)
<: "PASS: not true == false\n"
