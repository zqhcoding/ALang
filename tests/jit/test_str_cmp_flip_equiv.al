#!al
# Semantics lock for the guard direction-flip pattern (JIT coverage work).
#
# char_at's real shape: the loop condition matches rarely (one 'a' per
# 26-char window), so the recorded guard direction flips every window. The
# upcoming flip-retention policy keeps such traces cached instead of evicting
# on every direction change; this test pins the exact per-window semantics
# both directions must produce while the churn happens. Dual mode (.jitoff).

alpha = "abcdefghijklmnopqrstuvwxyz"

# -- one match per window across many windows
windows = 5000 : int
hitA = 0 : int
sumZ = 0 : int
o = 0 : int
while o < windows {
  j = 0 : int
  while j < 26 {
    c = alpha[j]
    if c == "a" {
      hitA = hitA + 1
    } else {
      if c == "z" {
        sumZ = sumZ + 1
      }
    }
    j = j + 1
  }
  o = o + 1
}
assert(hitA == windows, "exactly one 'a' per window, got: " + str(hitA))
assert(sumZ == windows, "exactly one 'z' per window, got: " + str(sumZ))

# -- alternation with a mid-loop bound change: first half counts 'a' matches,
#    second half counts 'b' matches, same loop shape (direction flips once)
halfHits = 0 : int
bHits = 0 : int
o = 0 : int
while o < 1000 {
  j = 0 : int
  while j < 26 {
    c = alpha[j]
    if o < 500 {
      if c == "a" {
        halfHits = halfHits + 1
      }
    } else {
      if c == "b" {
        bHits = bHits + 1
      }
    }
    j = j + 1
  }
  o = o + 1
}
assert(halfHits == 500, "500 windows x one 'a'")
assert(bHits == 500, "500 windows x one 'b'")

<: "PASS: test_str_cmp_flip_equiv"
