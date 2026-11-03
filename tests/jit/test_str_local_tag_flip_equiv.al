#!al
# Semantics lock for slot-tag churn on a reused string/int local (JIT work).
#
# The string-subscript trace adds a string GUARD_TYPE variant; this pins the
# deopt contract when one local alternates between string and int tags every
# iteration: both the string compare and the arithmetic consumer must see the
# correct current value, with no stale-tag reads. Dual mode (.jitoff).

s = "abcdefghijklmnopqrstuvwxyz"

# Hand-computed expectation: for i in 0..999, ch holds s[i % 26] for the
# compare ('a' hits at i % 26 == 0: 39 of them), then ch holds the int i for
# the arithmetic (sum 0..999 = 499500).
acc = 0
ch = "x"
i = 0 : int
while i < 1000 {
  ch = s[i % 26]
  if ch == "a" {
    acc = acc + 1
  }
  ch = i
  acc = acc + ch
  i = i + 1
}
assert(acc == 499539, "string-hit count 39 + int sum 499500, got: " + str(acc))

# Reverse churn order: int first, then string consumer in the same iteration.
# 'z' hits at i % 26 == 25: 38 of them.
acc2 = 0
ch2 = 0
i = 0 : int
while i < 1000 {
  ch2 = i
  acc2 = acc2 + ch2
  ch2 = s[i % 26]
  if ch2 == "z" {
    acc2 = acc2 + 1
  }
  i = i + 1
}
assert(acc2 == 499538, "int sum 499500 + 'z'-hit count 38, got: " + str(acc2))

# Flip twice inside one iteration (string -> int -> string).
# First 'a' hits: i % 26 == 0 for i in 0..499 -> 20. Second 'a' hits:
# (i+1) % 26 == 0 -> 19. Sum of 2i over 0..499 = 249500.
acc3 = 0
ch3 = "x"
i = 0 : int
while i < 500 {
  ch3 = s[i % 26]
  if ch3 == "a" {
    acc3 = acc3 + 1
  }
  ch3 = i * 2
  acc3 = acc3 + ch3
  ch3 = s[(i + 1) % 26]
  if ch3 == "a" {
    acc3 = acc3 + 100
  }
  i = i + 1
}
assert(acc3 == 251420, "double-flip accumulators, got: " + str(acc3))

<: "PASS: test_str_local_tag_flip_equiv"
