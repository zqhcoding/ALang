#!al
# Test readline() intrinsic
# Reads from stdin (empty in test runner, returns "")

s = readline()
assert(s.len == 0)
assert(s == "")

<: "readline test passed!\n"
