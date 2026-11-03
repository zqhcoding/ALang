#!al
# Traced-coverage guard for the int() intrinsic in hot loops (JIT coverage).
#
# The .jitdump marker (matched against the .expected "Trace IR" pattern)
# asserts this loop actually compiles to a trace - not merely that the values
# are right (the dual-mode semantics lock lives in test_int_cast_loop_equiv).
# The shape is binop_int's: a pure int accumulator loop whose int() cast was
# previously a permanent recording blocker (LoadIntrin/CallIntrin outside the
# loop whitelist).

function bench() {
  n = 100000 : int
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
  <: "acc=" + str(a + b + c + d + e)
}
bench()
