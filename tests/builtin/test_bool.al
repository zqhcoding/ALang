# Test bool() builtin - SPEC 18.6
# bool(x) -> bool: converts to boolean (0/empty string/void -> false, others -> true)

# int to bool
assert(bool(0) == false)
assert(bool(1) == true)
assert(bool(-1) == true)
assert(bool(42) == true)
assert(bool(-42) == true)

# float to bool
assert(bool(0.0) == false)
assert(bool(3.14) == true)
assert(bool(-3.14) == true)
assert(bool(0.0001) == true)

# string to bool (non-empty -> true)
assert(bool("") == false)
assert(bool("hello") == true)
assert(bool(" ") == true)  # space is non-empty
assert(bool("0") == true)  # "0" string is non-empty -> true

# bool to bool (identity)
assert(bool(true) == true)
assert(bool(false) == false)

# void to bool
assert(bool(void) == false)

# bytes to bool (non-empty -> true)
assert(bool(b"") == false)
assert(bool(b"x") == true)
assert(bool(b"\x00") == true)  # 1-byte bytes is non-empty

# list to bool (per SPEC: only 0/empty-string/void are false; empty list is true)
assert(bool([]) == true)
assert(bool([1]) == true)
assert(bool([0]) == true)  # list with 0 element is non-empty

# dict to bool (per SPEC: only 0/empty-string/void are false; empty dict is true)
assert(bool({}) == true)
assert(bool({"k": "v"}) == true)

# set to bool (per SPEC: empty set is true)
assert(bool(set()) == true)
assert(bool(set(1)) == true)

# Return type is always bool
assert(type(bool(0)).name == "bool")
assert(type(bool(42)).name == "bool")
assert(type(bool("hello")).name == "bool")
assert(type(bool(void)).name == "bool")

print("test_bool: PASS")
