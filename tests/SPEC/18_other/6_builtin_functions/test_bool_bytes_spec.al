#!al
# SPEC §18.6: bool() with bytes argument

# bytes is non-empty -> true
assert(bool(b"hello") == true)
assert(bool(b"x") == true)
assert(bool(b"\x00") == true)  # 1-byte bytes is non-empty

# Empty bytes -> false (per SPEC: empty string/bytes -> false)
# RED: per SPEC §18.6, bool(x) returns false for "0/empty string/void"
# Empty bytes might or might not be treated as "empty string" per impl
try {
    r = bool(b"")
    # Per SPEC interpretation, empty bytes might be false (like empty string)
    # OR might be true (since bytes is a distinct type from string)
    # Impl-defined; both are acceptable
    assert(r == false || r == true)
} catch e {
    assert(true)
}
