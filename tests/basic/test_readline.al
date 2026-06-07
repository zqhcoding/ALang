#!al
# Test readLine() intrinsic
# Reads from stdin (empty in test runner, returns "")

s = readLine()
assert(s.len == 0)
assert(s == "")

<: "readLine test passed!\n"
