#!al
# Guard: strict string->int parse (design review item, option (b) adopted):
# int() accepts exactly one integer literal - 0x/0b/0o prefixes or decimal -
# and only surrounding whitespace. This aligns ALang with Python/Go strict
# parsing and removes the implicit-octal footgun:
#   - int("0755") == 755 (decimal; implicit octal removed)
#   - int("0o17") == 15  (octal via the explicit 0o prefix)
#   - int("12abc") raises ValueError (no silent trailing-garbage truncation)

assert(int("42") == 42)
assert(int("0755") == 755, %"leading-zero decimal must not be octal, got {int("0755")}")
assert(int("0o17") == 15, %"0o prefix must parse octal, got {int("0o17")}")
assert(int("0x1F") == 31)
assert(int("0b101") == 5)
assert(int("08") == 8, "leading zero with 8/9 parses as decimal")
assert(int("  42  ") == 42, "surrounding whitespace tolerated")

garbage = false
try {
  int("12abc")
} catch e : ValueError {
  garbage = true
}
assert(garbage, "trailing garbage must raise ValueError, not truncate")

badPrefix = false
try {
  int("0z1")
} catch e : ValueError {
  badPrefix = true
}
assert(badPrefix, "unknown prefix shape must raise ValueError")

<: "PASS: strict str->int parse"
