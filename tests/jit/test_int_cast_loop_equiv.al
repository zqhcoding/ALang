#!al
# Semantics lock for the int() intrinsic in hot-loop shapes (JIT coverage).
#
# binop_int's `e = e + int(i / 3)` currently blocks the whole loop from ever
# tracing (LoadIntrin/CallIntrin are outside the loop whitelist). The trace
# support will record int-on-int as identity and int-on-float as a range-
# guarded truncate; this test pins the exact numeric contract: truncate toward
# zero, OverflowError out of range, bool/string coercion, and the closed-form
# binop_int accumulator values. Dual mode (.jitoff).

# -- unit shapes
assert(int(2.9) == 2, "truncate toward zero (positive)")
assert(int(-2.9) == -2, "truncate toward zero (negative)")
assert(int(7 / 2) == 3, "int(3.5)")
assert(int(-7 / 2) == -3, "int(-3.5) truncates toward zero, not floor")
assert(int(5) == 5, "int-on-int identity")
assert(int(true) == 1)
assert(int(false) == 0)
assert(int("42") == 42, "string parse")

# -- out-of-range float throws OverflowError
caught = false
try {
  int(1e300)
} catch e : OverflowError {
  caught = true
}
assert(caught, "int(1e300) must throw OverflowError")

# -- exact binop_int body, n = 1000, closed-form expectations:
#    a = sum i            = 499500
#    b = -sum i           = -499500
#    c = sum 2i           = 999000
#    d = sum (i % 7)      = 142*21 + (0+1+2+3+4+5) = 2997
#    e = sum int(i / 3)   = 3*sum(0..332) + 333     = 166167
n = 1000 : int
a = 0 : int
b = 0 : int
c = 0 : int
d = 0 : int
e = 0 : int
i = 0 : int
while i < n {
  a = a + i
  b = b - i
  c = c + i * 2
  d = d + i % 7
  e = e + int(i / 3)
  i = i + 1
}
assert(a == 499500, "a closed form")
assert(b == -499500, "b closed form")
assert(c == 999000, "c closed form")
assert(d == 2997, "d closed form")
assert(e == 166167, "e closed form (int truncation of float division)")

# -- int() inside a mixed loop with a float local consumer
total = 0 : int
i = 0 : int
while i < 100 {
  f = i * 1.5
  total = total + int(f)
  i = i + 1
}
# sum int(1.5i) for i in 0..99: even i give 3i/2 exactly (3*sum 0..49 = 3675),
# odd i give trunc(3k + 1.5) = 3k + 1 (3*sum 0..49 + 50 = 3725) -> 7400.
assert(total == 7400, "sum int(1.5i), got: " + str(total))

<: "PASS: test_int_cast_loop_equiv"
