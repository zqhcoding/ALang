#!al
# Element-wise list comparison helper logic shared by operator/array tests.
# Container == is object identity (SPEC 4.2: same-type objects compare by
# pointer), so value comparison must walk elements.

function ListEq(x, y) {
    if x.len != y.len {
        return false
    }
    i = 0
    while i < x.len {
        xe = x[i]
        ye = y[i]
        if type(xe).name == "list" {
            if !ListEq(xe, ye) {
                return false
            }
        } else {
            if xe != ye {
                return false
            }
        }
        i += 1
    }
    return true
}

# --- coercion matrix (SPEC 4.2 table + special behaviors) ---

# int x int -> int (except / -> float; SPEC 4.2: unlike C/C++)
assert(7 + 2 == 9 && 7 - 2 == 5 && 7 * 2 == 14)
assert(type(7 + 2).name == "int")
q = 20 / 5
assert(q == 4 && type(q).name == "float", "int/int must be true division -> float")
assert(10 / 4 == 2.5)
assert(7 / 2 == 3.5)

# int/float mixing -> float
assert(2 + 0.5 == 2.5 && 0.5 + 2 == 2.5)
assert(type(2 + 0.5).name == "float" && type(0.5 * 2).name == "float")
assert(3 * 1.5 == 4.5 && 1.5 * 3 == 4.5)

# str + str -> str (only +)
assert("ab" + "cd" == "abcd")

# str with numbers -> TypeError (no implicit concat, 4.2 / 9.2)
function ExpectTypeError(fn) {
    ok = false
    try {
        fn()
    } catch e {
        ok = true
    }
    assert(ok, "expected TypeError")
}
function AddStrInt() {
    return "a" + 1
}
function AddIntStr() {
    return 1 + "a"
}
function AddStrFloat() {
    return "a" + 1.5
}
function SubStr() {
    return "ab" - "b"
}
function MulStr() {
    return "ab" * 2
}
ExpectTypeError(AddStrInt)
ExpectTypeError(AddIntStr)
ExpectTypeError(AddStrFloat)
ExpectTypeError(SubStr)
ExpectTypeError(MulStr)

# bool arithmetic -> TypeError (SPEC 4.2: bool never participates in math)
function AddBoolBool() {
    return true + true
}
function AddBoolInt() {
    return true + 1
}
ExpectTypeError(AddBoolBool)
ExpectTypeError(AddBoolInt)

# list + list -> new list; list + scalar -> new list (SPEC 4.2 special rules)
a = [1, 2]
b = a + [3, 4]
assert(ListEq(b, [1, 2, 3, 4]))
assert(ListEq(a, [1, 2]), "list concat must not touch the operand")
assert(id(b) != id(a), "concat must build a new list")
c = a + 3
assert(ListEq(c, [1, 2, 3]))
assert(ListEq(a, [1, 2]), "scalar append must return a new list")

# scalar + list -> TypeError (asymmetry: only list + scalar is defined)
function AddScalarList() {
    return 5 + [1]
}
ExpectTypeError(AddScalarList)

# division/modulo by zero -> ZeroDivisionError, int and float (4.2)
function ExpectZeroDiv(fn) {
    ok = false
    try {
        fn()
    } catch e {
        ok = true
    }
    assert(ok, "expected ZeroDivisionError")
}
function DivInt() {
    return 1 / 0
}
function DivFloat() {
    return 1.0 / 0.0
}
function DivFloatInt() {
    return 1.0 / 0
}
function ModInt() {
    return 5 % 0
}
function ModFloat() {
    return 5.0 % 0.0
}
ExpectZeroDiv(DivInt)
ExpectZeroDiv(DivFloat)
ExpectZeroDiv(DivFloatInt)
ExpectZeroDiv(ModInt)
ExpectZeroDiv(ModFloat)

# modulo numeric semantics
assert(7 % 3 == 1)
assert(7.5 % 2 == 1.5)

# tilde duality (4.3.6): int bitwise-not, list reverse (new list)
assert(~0 == -1 && ~1 == -2 && ~(-1) == 0 && ~255 == -256)
lst = [1, 2, 3]
rev = ~lst
assert(ListEq(rev, [3, 2, 1]))
assert(ListEq(lst, [1, 2, 3]), "~list must build a new reversed list")
assert(id(rev) != id(lst))

# tilde on non-int non-list -> TypeError
function TildeStr() {
    return ~"a"
}
ExpectTypeError(TildeStr)

# comparison rules (SPEC 4.2 comparison type rules)
assert(1 < 1.5 && 2.0 == 2 && 3 >= 2.5)
assert("B" < "a", "string compare is codepoint order")
assert("abc" == "abc")
assert(false < true, "bool compare false < true")

ok = 1 == "1"
assert(ok == false, "cross-type == must be false")
ok = 1 != "1"
assert(ok == true, "cross-type != must be true")
ok = 1 < "1"
assert(ok == false, "cross-type ordering must be false")

v = void
assert(v == void)
assert(!(v == 0))
assert(!(v == ""))

# bitwise & | ^ and shifts (4.3). Parenthesized: comparisons bind tighter
# than & per SPEC 15 (see tests/operators/test_prec_eq_vs_bitand.al).
assert((6 & 3) == 2 && (6 | 3) == 7 && (6 ^ 3) == 5)
assert(5 >> 1 == 2)
assert(-4 >> 1 == -2, ">> is arithmetic shift")
assert(1 << 63 == -9223372036854775808, "<< wraps in 64-bit two's complement")
ok = false
try {
    x = 1 << 64
} catch e {
    ok = true
}
assert(ok, "shift count 64 must raise ValueError")
ok = false
try {
    x = 1 << -1
} catch e {
    ok = true
}
assert(ok, "negative shift count must raise ValueError")

# bitwise ops are int-only
function AndStr() {
    return "a" & 1
}
ExpectTypeError(AndStr)

<: "coercion-matrix OK"
