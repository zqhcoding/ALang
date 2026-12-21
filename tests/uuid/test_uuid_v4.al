#!al
# Guard: uuid.v4 builds RFC 4122 version 4 identifiers, and parse and format
# convert between their canonical text and the 16 raw bytes.
import uuid

function IsLowerHex(c) {
    return (c >= "0" && c <= "9") || (c >= "a" && c <= "f")
}

# Canonical shape: 8-4-4-4-12 lowercase hex digits joined by hyphens.
value = uuid.v4()
assert(value.len == 36, "a canonical uuid has 36 characters, got " + str(value.len))
assert(value[8] == "-" && value[13] == "-" && value[18] == "-" && value[23] == "-", "hyphens at 8, 13, 18 and 23")
i = 0
while i < 36 {
    if i != 8 && i != 13 && i != 18 && i != 23 {
        assert(IsLowerHex(value[i]), "lowercase hex digit at " + str(i) + ": " + value[i])
    }
    i += 1
}
assert(value[14] == "4", "the version field is 4")
variant = value[19]
assert(variant == "8" || variant == "9" || variant == "a" || variant == "b", "the variant field is 10xx: " + variant)

# Generated values do not repeat.
seen = {}
count = 0
while count < 2000 {
    key = uuid.v4()
    assert(!seen.contains(key), "uuid.v4 repeated a value")
    seen[key] = true
    count += 1
}

# parse and format round-trip.
raw = uuid.parse(value)
assert(raw.len == 16, "parse yields 16 bytes, got " + str(raw.len))
assert(uuid.format(raw) == value, "format(parse(value)) is the value")

# The raw bytes carry the same version and variant fields.
assert((raw[6] & 0xF0) == 0x40, "version bits in the raw bytes")
assert((raw[8] & 0xC0) == 0x80, "variant bits in the raw bytes")

# Parse accepts the compact form and upper case letters.
compact = value.replace("-", "")
assert(uuid.parse(compact).hex() == raw.hex(), "the 32-digit form parses to the same bytes")
upper = value.upper()
assert(uuid.format(uuid.parse(upper)) == value, "upper case letters parse and format lower case")

# Format is the inverse of parse for a fixed value.
assert(uuid.format(b"\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f") ==
    "00010203-0405-0607-0809-0a0b0c0d0e0f", "format renders the bytes in groups")

# Invalid input.
function ParseFails(text) {
    try {
        uuid.parse(text)
    } catch e : ValueError {
        return true
    }
    return false
}
assert(ParseFails(""), "an empty string")
assert(ParseFails("00010203-0405-0607-0809-0a0b0c0d0e0g"), "a non-hex digit")
assert(ParseFails("000102030405060708090a0b0c0d0e0ff"), "31 digits")
assert(ParseFails("0001020-30405-0607-0809-0a0b0c0d0e0f"), "a hyphen at the wrong position")

# Wrong argument types.
failed = false
try {
    uuid.format("00010203-0405-0607-0809-0a0b0c0d0e0f")
} catch e : TypeError {
    failed = true
}
assert(failed, "format requires bytes")
failed = false
try {
    uuid.format(b"\x00\x01")
} catch e : ValueError {
    failed = true
}
assert(failed, "format requires exactly 16 bytes")

<: "PASS uuid"
