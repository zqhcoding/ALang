#!al
# Test void keyword as literal expression

# void as literal
x = void
assert(x == void)

# void in assignment
y : void = void
assert(y == void)

# void from dict.get missing key
d = dict("key", 42)
missing = d.get("missing")
assert(missing == void)
assert(missing != 42)
assert(missing != false)

<: "void literal tests passed!\n"