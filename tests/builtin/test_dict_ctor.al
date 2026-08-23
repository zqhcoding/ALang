# Test dict() builtin - SPEC 18.6
# dict(k, v, ...) -> dict: build dict from key-value pairs (even # args)

# Empty dict
d1 = dict()
assert(type(d1).name == "dict")
assert(d1.len == 0)

# Single key-value pair
d2 = dict("key", "value")
assert(d2.len == 1)
assert(d2["key"] == "value")

# Multiple key-value pairs
d3 = dict("a", 1, "b", 2, "c", 3)
assert(d3.len == 3)
assert(d3["a"] == 1)
assert(d3["b"] == 2)
assert(d3["c"] == 3)

# Mixed key/value types
d4 = dict("str_key", "str_val", 42, "int_key", true, false)
assert(d4.len == 3)

# Overwriting keys (later wins)
d5 = dict("k", "first", "k", "second")
assert(d5.len == 1)
assert(d5["k"] == "second")

# Odd number of args throws
try {
    dict("only_one_arg")
    assert(false, "dict(odd args) should throw")
} catch e {
    assert(true)
}

try {
    dict("k1", "v1", "k2")
    assert(false, "dict(odd args) should throw")
} catch e {
    assert(true)
}

# Return type is always dict
assert(type(dict()).name == "dict")
assert(type(dict("k", "v")).name == "dict")

print("test_dict_ctor: PASS")
