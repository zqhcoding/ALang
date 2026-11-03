#!al
# Semantics lock for hot-loop string equality (JIT coverage work).
#
# The string-compare trace guard will compile `c == const` as an interned
# pointer comparison for borrow-provenance operands; this pins the CONTENT
# equality contract every implementation choice must preserve: single-char
# and multi-char constants, borrowed char vs borrowed char, borrowed char vs
# runtime-built (non-intern) string, and the if/else shape whose merge the
# forward-jump continuation must record correctly. Dual mode (.jitoff).

s = "abcabc"

# -- single-char const: match and mismatch branches, if/else shape
cntA = 0 : int
other = 0 : int
i = 0 : int
while i < s.len {
  c = s[i]
  if c == "a" {
    cntA = cntA + 1
  } else {
    other = other + 1
  }
  i = i + 1
}
assert(cntA == 2, "two 'a' in abcabc, got: " + str(cntA))
assert(other == 4, "four non-'a', got: " + str(other))

# -- borrowed char vs multi-char const is always false (content lengths differ)
cntAB = 0 : int
i = 0 : int
while i < s.len {
  c = s[i]
  if c == "ab" {
    cntAB = cntAB + 1
  }
  i = i + 1
}
assert(cntAB == 0, "single char never equals 'ab'")

# -- borrowed vs borrowed: compare every char against a fixed borrowed char
cntPair = 0 : int
i = 0 : int
while i < s.len {
  c = s[i]
  if c == s[0] {
    cntPair = cntPair + 1
  }
  i = i + 1
}
assert(cntPair == 2, "two chars equal s[0] ('a')")

# -- borrowed char vs runtime-built (non-intern) string
built = "ab" + "c"
assert(s[0] + s[1] + s[2] == built, "content equality across intern/provenance")
w = 0 : int
j = 0 : int
while j < s.len {
  if s[j] == built[0] {
    w = w + 1
  }
  j = j + 1
}
assert(w == 2, "borrowed char equals built[0] twice")

# -- inequality direction: != on strings in a hot loop
neq = 0 : int
i = 0 : int
while i < s.len {
  c = s[i]
  if c != "b" {
    neq = neq + 1
  }
  i = i + 1
}
assert(neq == 4, "four chars are not 'b'")

# -- larger hot loop mixing match counting and else-branch work (flip shape)
s2 = "abcdefghijklmnopqrstuvwxyz"
hitA = 0 : int
sumLen = 0 : int
o = 0 : int
while o < 2000 {
  j = 0 : int
  while j < 26 {
    c = s2[j]
    if c == "a" {
      hitA = hitA + 1
    } else {
      sumLen = sumLen + 1
    }
    j = j + 1
  }
  o = o + 1
}
assert(hitA == 2000, "one 'a' per 26-char window")
assert(sumLen == 2000 * 25, "25 else-branches per window")

<: "PASS: test_str_cmp_hot_equiv"
