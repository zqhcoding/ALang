#!al

# SPEC 9.7.10: clear

lst = [1, 2, 3]
lst.clear()
assert(lst.len == 0)
assert(lst.empty())
<: "PASS: §9.7.10 clear\n"
