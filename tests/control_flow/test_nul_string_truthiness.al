#!al
# Guard: a non-empty string whose first byte is NUL must be truthy in a
# condition (SPEC truthiness: non-empty string -> true). The VM truthiness
# check uses strlen, which stops at the first NUL, so "\x00" (len 1) and
# "\x00ab" are currently treated as falsy -- a silent value-dependent branch.
# Desired: truthiness follows the real byte/codepoint length.
# See reviews/issues/ for the matching entry.

t = "\x00"
assert(t.len == 1, "single-NUL string has length 1, got " + str(t.len))
assert(t != "", "single-NUL string must not compare equal to empty string")
if t {
    print("truthy ok")
} else {
    assert(false, "single-NUL non-empty string must be truthy")
}

u = "\x00ab"
assert(u.len == 3, "NUL-leading string has length 3, got " + str(u.len))
if u {
    print("truthy ok 2")
} else {
    assert(false, "NUL-leading non-empty string must be truthy")
}

<: "PASS: NUL string truthiness"
