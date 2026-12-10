#!al
# Guard: the arity contract of the pure builtin family. Each function
# documents an exact or minimum arity in the builtin table; a call outside
# that shape is a TypeError with a guiding message, never a silent default
# or a stack-slot read. The matrix pins the arity faces that the earlier
# per-function guards do not cover.

function ExpectTypeError(thunk, label) {
    threw = false
    got = ""
    try {
        thunk()
    } catch e {
        threw = true
        got = type(e).name
    }
    assert(threw, label + ": expected an exception, got none")
    assert(got == "TypeError", label + ": expected TypeError, got " + got)
}

# exactly-1 arity
ExpectTypeError(function() { return type() }, "type() zero args")
ExpectTypeError(function() { return type(1, 2) }, "type() two args")
ExpectTypeError(function() { return len() }, "len() zero args")
ExpectTypeError(function() { return len("ab", 1) }, "len() two args")
ExpectTypeError(function() { return chr() }, "chr() zero args")
ExpectTypeError(function() { return ord() }, "ord() zero args")
ExpectTypeError(function() { return abs() }, "abs() zero args")
ExpectTypeError(function() { return hex() }, "hex() zero args")
ExpectTypeError(function() { return hash() }, "hash() zero args")
ExpectTypeError(function() { return id() }, "id() zero args")
ExpectTypeError(function() { return repr() }, "repr() zero args")
ExpectTypeError(function() { return dir() }, "dir() zero args")
ExpectTypeError(function() { return callable() }, "callable() zero args")
ExpectTypeError(function() { return any() }, "any() zero args")
ExpectTypeError(function() { return all() }, "all() zero args")
ExpectTypeError(function() { return vars() }, "vars() zero args")

# exactly-2 arity
ExpectTypeError(function() { return isinstance(1) }, "isinstance() one arg")
ExpectTypeError(function() { return isinstance(1, "int") }, "isinstance() string type")
ExpectTypeError(function() { return hasattr(1) }, "hasattr() one arg")

# 2-or-3 arity
ExpectTypeError(function() { return getattr(1) }, "getattr() one arg")
ExpectTypeError(function() { return getattr(1, "a", 1, 2) }, "getattr() four args")

# minimum arity
ExpectTypeError(function() { return min() }, "min() zero args")
ExpectTypeError(function() { return max() }, "max() zero args")
ExpectTypeError(function() { return zip([1]) }, "zip() one list")
ExpectTypeError(function() { return zip() }, "zip() zero args")

# format: 1 or 2
ExpectTypeError(function() { return format() }, "format() zero args")
ExpectTypeError(function() { return format(1, "d", "x") }, "format() three args")

# the valid shapes still work (sanity so the matrix cannot silently drift
# into rejecting everything)
assert(type(1).name == "int", "type(1) sanity")
assert(len("ab") == 2, "len sanity")
assert(isinstance(1, int), "isinstance sanity")
assert(hasattr(1, "x") == false, "hasattr sanity")
class SanityBox {
    k = "v"
}
sanityObj = SanityBox()
assert(getattr(sanityObj, "k", "dflt") == "v", "getattr found sanity")
assert(getattr(sanityObj, "missing", "dflt") == "dflt", "getattr default sanity")
assert(min(3, 1) == 1, "min sanity")
assert(max(3, 1) == 3, "max sanity")
assert(callable(1) == false, "callable sanity")
assert(callable(assert) == true, "callable(fn) sanity")
assert(vars(1).len == 0, "vars sanity")
assert(any([false, true]), "any sanity")
assert(all([true, true]), "all sanity")
assert(format(255, "x") == "ff", "format sanity")

print("test_builtin_arity_matrix passed")
