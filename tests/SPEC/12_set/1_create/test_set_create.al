#!al

# SPEC 12.1: Set creation

s = {1, 2, 3}
assert(s.len == 3)

e = set()
assert(e.len == 0)

s3 = set(10, 20, 30)
assert(s3.len == 3)

# Deduplication
s4 = {1, 2, 2, 3, 3, 3}
assert(s4.len == 3)

# Int and string "1" are distinct
s5 = {1, "1"}
assert(s5.len == 2)

<: "PASS: §12.1 set creation\n"
