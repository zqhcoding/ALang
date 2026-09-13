#!al
# Positive pins: condition truthiness per the implementation contract.
# - 0 / 0.0 / void / empty string are falsy; non-empty string and "0" truthy
# - a string containing an embedded NUL after at least one byte is truthy
#   (the single-NUL / NUL-leading edge is covered by test_nul_string_truthiness)
# - list/dict/object conditions raise TypeError (not truth-usable)

if 0 {
    assert(false, "0 must be falsy")
}
if 0.0 {
    assert(false, "0.0 must be falsy")
}
if void {
    assert(false, "void must be falsy")
}
if "" {
    assert(false, "empty string must be falsy")
}
if "0" {
    # truthy: non-empty string
} else {
    assert(false, '"0" must be truthy (non-empty string)')
}
if "a\x00b" {
    # truthy: starts with a non-NUL byte
} else {
    assert(false, "string with embedded NUL after leading bytes must be truthy")
}
if -1 {
    # truthy: non-zero
} else {
    assert(false, "-1 must be truthy")
}

caught = false
try {
    if [] {
        print("unreachable")
    }
} catch e {
    caught = true
    assert(type(e).name == "TypeError", "list condition must raise TypeError, got " + type(e).name)
}
assert(caught, "list condition must raise TypeError, not silently pass/fail")

caught2 = false
try {
    if {} {
        print("unreachable")
    }
} catch e {
    caught2 = true
}
assert(caught2, "dict condition must raise TypeError")

<: "PASS: condition truthiness"
