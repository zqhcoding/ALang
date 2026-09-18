#!al
# RED guard: dict/set must reject nested-list keys and elements.
# SPEC 18.6: unsupported key/element types for dict/set (e.g. a nested
# list) must raise TypeError. The current implementation accepts list keys
# literals, subscript store) and hashes them by object identity, so a
# content-equal lookup misses and mutating a stored key strands the entry.

# dict() intrinsic
ok = false
try {
    bad = dict([1, 2], 3)
} catch e {
    ok = true
}
assert(ok, "dict(list-key, v) must raise TypeError")

# set() intrinsic
ok = false
try {
    bad = set([1, 2])
} catch e {
    ok = true
}
assert(ok, "set(list-element) must raise TypeError")

# dict literal with list key
ok = false
try {
    bad = {[1, 2]: 3}
} catch e {
    ok = true
}
assert(ok, "dict literal with list key must raise TypeError")

# subscript store with list key
ok = false
try {
    d = {}
    d[[1, 2]] = 3
} catch e {
    ok = true
}
assert(ok, "d[[1,2]] = 3 must raise TypeError")

<: "dict-list-key-reject OK"
