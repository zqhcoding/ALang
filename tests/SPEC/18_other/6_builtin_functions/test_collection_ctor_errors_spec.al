#!al
# SPEC §18.6: collection constructor error paths

# dict with odd number of args throws TypeError (per SPEC §18.6)
try {
    dict("only_one_arg")
    assert(false, "dict(odd args) should throw")
} catch e {
    assert(type(e).name == "TypeError", "dict(odd args) should throw TypeError, got: " + type(e).name)
}

try {
    dict("k1", "v1", "k2")
    assert(false, "dict(odd args) should throw")
} catch e {
    assert(type(e).name == "TypeError", "dict(odd args) should throw TypeError, got: " + type(e).name)
}

# dict with no args returns empty dict (per SPEC)
assert(dict().len == 0)

# list with no args returns empty list
assert(list().len == 0)

# set with no args returns empty set
assert(set().len == 0)

# set with various types
s1 = set(1, 2, 3)
assert(s1.len == 3)

# set deduplicates
s2 = set(1, 1, 1)
assert(s2.len == 1)
