# Test set() builtin - SPEC 18.6
# set(...) -> set: build set from args (deduplicates)

# Empty set
s1 = set()
assert(type(s1).name == "set")
assert(s1.len == 0)

# Single element
s2 = set(42)
assert(s2.len == 1)
assert(s2.contains(42))

# Multiple elements
s3 = set(1, 2, 3)
assert(s3.len == 3)
assert(s3.contains(1))
assert(s3.contains(2))
assert(s3.contains(3))

# Duplicates are removed
s4 = set(1, 2, 2, 3, 3, 3)
assert(s4.len == 3)

# Mixed types
s5 = set(1, "hello", true, 3.14)
assert(s5.len == 4)
assert(s5.contains(1))
assert(s5.contains("hello"))
assert(s5.contains(true))
assert(s5.contains(3.14))

# Set from list elements (set itself takes args, not a list)
s6 = set(1, 2, 3)
assert(s6.toList().len == 3)

# Return type is always set
assert(type(set()).name == "set")
assert(type(set(1)).name == "set")

print("test_set_ctor: PASS")
