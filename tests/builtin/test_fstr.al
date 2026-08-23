# Test fstr() builtin - SPEC 18.6
# fstr(...) -> str: concatenates all args' string forms (no {...} interpolation)

# Empty args returns empty string
s1 = fstr()
assert(s1 == "")

# Single arg
s2 = fstr("hello")
assert(s2 == "hello")

# Multiple args
s3 = fstr("hello", " ", "world")
assert(s3 == "hello world")

# Mixed types: int, float, bool, void
s4 = fstr("int=", 42, " bool=", true, " void=", void)
assert(s4.contains("int="))
assert(s4.contains("42"))
assert(s4.contains("bool="))
assert(s4.contains("true"))
assert(s4.contains("void="))

# Just numbers
s5 = fstr(1, 2, 3)
assert(s5.contains("1"))
assert(s5.contains("2"))
assert(s5.contains("3"))

# Bytes arg
s6 = fstr(b"hello")
assert(s6.contains("hello") || s6.len > 0)

# List arg
s7 = fstr([1, 2, 3])
assert(type(s7).name == "str")
assert(s7.len > 0)

# Return type is always str
assert(type(fstr()).name == "str")
assert(type(fstr("hello")).name == "str")
assert(type(fstr(42)).name == "str")

print("test_fstr: PASS")
