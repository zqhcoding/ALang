#!al
# Guard: the type contract of the pure builtin family. Each function
# documents its accepted argument types; a value outside the table is a
# TypeError with a guiding message. The matrix pins the type-rejection
# faces that the earlier per-function guards do not cover.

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

function ExpectValueError(thunk, label) {
    threw = false
    got = ""
    try {
        thunk()
    } catch e {
        threw = true
        got = type(e).name
    }
    assert(threw, label + ": expected an exception, got none")
    assert(got == "ValueError", label + ": expected ValueError, got " + got)
}

# numeric conversion family
ExpectTypeError(function() { return len(42) }, "len(int)")
ExpectTypeError(function() { return chr("a") }, "chr(str)")
ExpectValueError(function() { return chr(-1) }, "chr negative")
ExpectValueError(function() { return chr(1114112) }, "chr beyond Unicode max")
ExpectTypeError(function() { return ord(97) }, "ord(int)")
ExpectTypeError(function() { return ord("") }, "ord empty string")
ExpectTypeError(function() { return abs("x") }, "abs(str)")
ExpectTypeError(function() { return hex("x") }, "hex(str)")
ExpectTypeError(function() { return oct(1.5) }, "oct(float)")
ExpectTypeError(function() { return bin(1.5) }, "bin(float)")

# attribute family: primitives carry no attribute surface
ExpectTypeError(function() { return getattr(1, "x") }, "getattr on int")
ExpectTypeError(function() { return setattr(1, "x", 1) }, "setattr on int")
ExpectTypeError(function() { return delattr(1, "x") }, "delattr on int")

# iteration family
ExpectTypeError(function() { return iter(42) }, "iter on int")
ExpectTypeError(function() { return next(42) }, "next on int")
ExpectTypeError(function() { return sum("ab") }, "sum on str")
ExpectTypeError(function() { return sum(1) }, "sum on int")
ExpectTypeError(function() { return sorted(42) }, "sorted on int")
ExpectTypeError(function() { return reversed(42) }, "reversed on int")
ExpectTypeError(function() { return enumerate(42) }, "enumerate on int")
ExpectTypeError(function() { return enumerate(1, 2) }, "enumerate(int, int)")
ExpectTypeError(function() { return map(1, 1) }, "map(int, int)")
ExpectTypeError(function() { return map("x", [1]) }, "map(str, list)")
ExpectTypeError(function() { return filter(1, [1]) }, "filter(int, list)")

# valid shapes stay working
assert(chr(65) == "A", "chr sanity")
assert(ord("A") == 65, "ord sanity")
assert(abs(-3) == 3, "abs sanity")
assert(hex(255) == "0xff", "hex sanity")
assert(oct(8) == "0o10", "oct sanity")
assert(bin(5) == "0b101", "bin sanity")
assert(sum([1, 2, 3]) == 6, "sum sanity")
assert(sorted([3, 1, 2])[0] == 1, "sorted sanity")
assert(len(list(reversed([1, 2]))) == 2, "reversed sanity")
assert(len(list(enumerate(["a"]))) == 1, "enumerate sanity")
assert(len(list(map(function(x) { return x * 2 }, [1, 2]))) == 2, "map sanity")
assert(len(list(filter(function(x) { return x > 0 }, [0, 1]))) == 1, "filter sanity")

print("test_builtin_type_matrix passed")
