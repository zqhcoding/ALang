#!al

# SPEC 12.3.3: pop

s = {42}
v = s.pop()
assert(v == 42 && s.len == 0)

s = {1, 2, 3}
x = s.pop()
assert(s.len == 2 && !s.contains(x))

<: "PASS: §12.3.3 pop\n"
