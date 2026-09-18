#!al
# String/bytes out-of-bounds and codepoint-boundary pins (SPEC 9.1/9.6.12/
# 9.6.13/9.8): s[i] raises when out of range (both signs), byte(i) raises,
# byte values are 0-255, bytes slices clamp silently, multi-byte characters
# are never split by codepoint slicing.

s = "你好"
assert(s[0] == "你" && s[1] == "好" && s[-1] == "好" && s[-2] == "你")

ok = false
try {
    c = s[2]
} catch e {
    ok = true
}
assert(ok, "s[2] on len-2 string must raise")

ok = false
try {
    c = s[-3]
} catch e {
    ok = true
}
assert(ok, "s[-3] on len-2 string must raise")

ok = false
try {
    v = s.byte(6)
} catch e {
    ok = true
}
assert(ok, "byte(6) on 6-byte string must raise")

# byte() yields 0-255 ints; invalid UTF-8 bytes still come through
b = s.bytes()
assert(b[0] == 228 && b[1] == 189)

# bytes slicing clamps (SPEC 9.8), step supported
raw = b"ABCDEF"
assert(str(raw[0:2]) == "AB")
assert(str(raw[3:100]) == "DEF")
assert(str(raw[-100:2]) == "AB")
assert(str(raw[::-1]) == "FEDCBA")
ok = false
try {
    z = raw[::0]
} catch e {
    ok = true
}
assert(ok, "bytes slice step=0 must raise")

# codepoint slicing never splits a multi-byte character
assert(str(s[0:1]) == "你")
assert(str(s[1:]) == "好")
assert(str(s[::]) == "你好")
assert(str(s[::-1]) == "好你")
assert(str(s[5:]) == "", "out-of-range slice clamps to empty")

# single ASCII indexing / byte agreement
t = "Aé"
assert(t.len == 2 && t.byteLen == 3)
assert(t.byte(1) == 0xC3 && t.byte(2) == 0xA9)

<: "string-index-oob OK"
