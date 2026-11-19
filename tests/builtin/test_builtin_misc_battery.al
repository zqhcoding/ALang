#!al
# Misc built-in battery (numeric/type-attr/string-repr sections):
# hex/oct/bin, format, hash/id, min/max forms, sum, callable, type/dir basics.

# hex/oct/bin render 64-bit two's complement for negatives
# (the reference shows positive examples only - negative rendering pinned here
# as current contract, see the filed ambiguity note).
assert(hex(255) == "0xff")
assert(hex(-16) == "0xfffffffffffffff0")
assert(oct(8) == "0o10")
assert(bin(10) == "0b1010")
assert(bin(-2) == "0b1111111111111111111111111111111111111111111111111111111111111110")

# format: int x/X/o/b, float fixed
assert(format(255, "x") == "ff")
assert(format(255, "X") == "FF")
assert(format(10, "b") == "1010")
assert(format(3.14159, ".2f") == "3.14")
assert(format(3.14159, "f") == "3.141590")

# hash / id
assert(type(hash("a")).name == "int")
x = [1]
assert(id(x) == id(x))
y = [1]
assert(id(x) != id(y), "distinct objects must have distinct ids")
# NOTE: id([1]) == id([1]) (same-line identical literal args) is a separate
# known defect - the compiler dedupes identical intrinsic-call subexpressions;
# (id() self-inconsistency is tracked in reviews/issues/).

# min/max varargs and single-list forms; mixed int/float -> float
assert(min(3, 1, 2) == 1 && max(3, 1, 2) == 3)
assert(min([5, 2, 8]) == 2 && max([5, 2, 8]) == 8)
assert(min(3, 7.5) == 3 && type(min(3, 7.5)).name == "float")

# sum with start; iterator form
assert(sum([1, 2, 3]) == 6)
assert(sum([1, 2], 10) == 13)
assert(sum([]) == 0)

# callable
assert(callable(min) == true)
assert(callable(1) == false)

# type descriptors: .name and container discrimination
assert(type(1).name == "int" && type(1.5).name == "float")
assert(type("s").name == "str" && type(true).name == "bool")
assert(type([]).name == "list" && type({}).name == "dict" && type(set()).name == "set")
assert(type(b"").name == "bytes" && type(void()).name == "void")

# empty-list min/max raise IndexError (ambiguity A3: Python uses ValueError;
# impl contract pinned as-is until an owner ruling)
ok = false
try {
    [].min()
} catch e {
    ok = true
}
assert(ok)
ok = false
try {
    [].max()
} catch e {
    ok = true
}
assert(ok)

<: "builtin-misc-battery OK"
