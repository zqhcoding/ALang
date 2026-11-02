#!al

# SPEC 12.3.11: toList
# NOTE: spec name is toList, not to_list

s = {4, 1}
l = s.toList()
assert(l.len == 2)

s = {1, 2, 3}
l = s.toList()
assert(l.len == 3)

<: "PASS: §12.3.11 toList\n"
