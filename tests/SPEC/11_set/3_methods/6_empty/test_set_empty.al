#!al

# §11.3.6: empty

assert(set().empty())

s = {1}
assert(!s.empty())

s = {1, 2, 3}
assert(!s.empty())
s.clear()
assert(s.empty())

<: "PASS: §11.3.6 empty\n"
