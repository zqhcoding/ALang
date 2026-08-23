# Test list() builtin - SPEC 18.6
# list(...) -> list: build list from args

# Empty list
l1 = list()
assert(type(l1).name == "list")
assert(l1.len == 0)

# Single element
l2 = list(42)
assert(l2.len == 1)
assert(l2[0] == 42)

# Multiple elements
l3 = list(1, 2, 3)
assert(l3.len == 3)
assert(l3[0] == 1)
assert(l3[1] == 2)
assert(l3[2] == 3)

# Mixed types
l4 = list(1, "hello", true, void, 3.14)
assert(l4.len == 5)
assert(l4[0] == 1)
assert(l4[1] == "hello")
assert(l4[2] == true)
assert(l4[3] == void)
assert(l4[4] == 3.14)

# List of lists
l5 = list([1, 2], [3, 4])
assert(l5.len == 2)
assert(l5[0][0] == 1)
assert(l5[1][1] == 4)

# Bytes element
l6 = list(b"hello")
assert(l6.len == 1)
assert(type(l6[0]).name == "bytes")

# Return type is always list
assert(type(list()).name == "list")
assert(type(list(1)).name == "list")

print("test_list_ctor: PASS")
