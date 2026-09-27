#!al
# Conversion intrinsic battery (SPEC 18.6 type-conversion + char sections).
# Pins include two documented-ambiguous lenient parses (int/float of trailing
# garbage), kept until an owner ruling changes them.

# bool truthiness table
assert(bool(0) == false && bool(0.0) == false && bool("") == false)
assert(bool(void) == false)
assert(bool([]) == false && bool({}) == false && bool(set()) == false)
assert(bool(1) == true && bool(0.5) == true && bool("a") == true)
assert(bool(b"") == false)
assert(bool(b"\x00") == true, "one byte (even NUL) is non-empty bytes -> truthy")

# int: float truncation toward zero, bool->0/1, str base-autodetect
assert(int(3.9) == 3 && int(-3.9) == -3)
assert(int(true) == 1 && int(false) == 0)
assert(int("42") == 42)
assert(int("0x1F") == 31, "0x prefix -> hex")
assert(int("017") == 17, "0 prefix -> decimal (strict)")
assert(int(" 12") == 12, "leading whitespace tolerated (ambiguity A2)")
raised = false
try {
  int("12abc")
} catch e : ValueError {
  raised = true
}
assert(raised, "trailing garbage raises ValueError (strict parse)")

function ExpectValueError(fn) {
    ok = false
    try {
        fn()
    } catch e {
        ok = true
    }
    assert(ok, "expected ValueError")
}
# "08"/"09" are decimal under the strict parse (no implicit octal)
assert(int("08") == 8 && int("09") == 9, "leading-zero decimal digits")

# float: int -> float, bool, str parse
assert(float(3) == 3.0 && type(float(3)).name == "float")
assert(float(true) == 1.0 && float(false) == 0.0)
assert(float("1.5") == 1.5 && type(float("1.5")).name == "float")
fRaised = false
try {
  float("1.5x")
} catch e : ValueError {
  fRaised = true
}
assert(fRaised, "trailing garbage raises ValueError (strict parse)")

# str / fstr
assert(str(42) == "42")
assert(str(true) == "true")
assert(str("s") == "s")

# bytes: str -> UTF-8, bytes passthrough identity
bv = bytes("hi")
assert(bv.len == 2)
same = bytes(bv)
assert(id(same) == id(bv), "bytes(bytes) returns the same object")

# fstr concatenates ToString of all args (no interpolation)
assert(fstr("a", 1, 2.5, true) == "a12.5true")

# void()
assert(type(void()).name == "void")

# chr / ord round trip + edges
assert(ord("A") == 65)
assert(ord("你") == 20320)
assert(chr(20320) == "你")
assert(chr(65) == "A")
function ChrRange() {
    return chr(0x110000)
}
function ChrNeg() {
    return chr(-1)
}
ExpectValueError(ChrRange)
ExpectValueError(ChrNeg)

<: "builtin-convert-battery OK"
