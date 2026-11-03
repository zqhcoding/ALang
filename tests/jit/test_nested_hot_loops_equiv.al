#!al
# Semantics lock for the outer-allocates / inner-hot-loop pattern (JIT work).
#
# char_at and dict_get_set both nest their hot loops inside an outer loop
# that allocates per iteration (fresh dict literal). The outer loop can never
# trace (the inner back-jump aborts outer recording), while the inner loop
# becomes traceable; this test pins that inner-loop state stays correct and
# the outer accumulators are exact under that asymmetry. Dual mode (.jitoff).

outer = 200 : int
grand = 0 : int
o = 0 : int
while o < outer {
  d = {}
  j = 0 : int
  while j < 20 {
    d[j] = j * 2
    j = j + 1
  }
  j = 0 : int
  while j < 20 {
    grand = grand + d[j]
    j = j + 1
  }
  o = o + 1
}
assert(grand == outer * 380, "sum 0,2,..,38 per window = 380, got: " + str(grand))

# -- same pattern with strings: fresh rebuilt string per outer iteration
alpha = "abcdefghijklmnopqrstuvwxyz"
charSum = 0 : int
o = 0 : int
while o < 300 {
  rebuilt = ""
  j = 0 : int
  while j < 26 {
    rebuilt = rebuilt + alpha[j]
    j = j + 1
  }
  if rebuilt == alpha {
    charSum = charSum + 1
  }
  o = o + 1
}
assert(charSum == 300, "every rebuilt string equals the source")

# -- mixed: inner loop accumulates into an outer-declared accumulator while
#    the outer loop also mutates a dict
acc = 0 : int
track = {}
o = 0 : int
while o < 100 {
  track[o] = 0
  j = 0 : int
  while j < 50 {
    acc = acc + 1
    j = j + 1
  }
  track[o] = acc
  o = o + 1
}
assert(acc == 100 * 50, "inner-loop increments")
assert(track[99] == 5000, "last window snapshot")

<: "PASS: test_nested_hot_loops_equiv"
