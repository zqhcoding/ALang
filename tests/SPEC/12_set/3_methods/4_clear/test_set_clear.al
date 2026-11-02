#!al

# SPEC 12.3.4: clear

s = {1, 2}
s.clear()
assert(s.len == 0)
assert(s.empty())

<: "PASS: §12.3.4 clear\n"
