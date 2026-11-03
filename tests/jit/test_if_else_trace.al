#!al
# Traced-coverage guard for the if/else merge (forward-jump continuation).
#
# An int accumulator loop whose body is an if/else with a rare taken branch:
# the recording follows the not-taken direction, the then-branch exits at
# its guard, and the merge's forward jump continues the recorded stream.
# The .jitdump marker asserts the loop compiles to a trace; the flip-retention
# policy must keep the trace cached across the direction flips (one hit per
# window) instead of evicting on every rare exit.

function bench() {
  outer = 4000 : int
  hit3 = 0 : int
  total = 0 : int
  o = 0 : int
  while o < outer {
    j = 0 : int
    while j < 26 {
      if j == 3 {
        hit3 = hit3 + 1
        total = total + 100
      } else {
        total = total + 1
      }
      j = j + 1
    }
    o = o + 1
  }
  assert(hit3 == outer, "one j==3 hit per window")
  assert(total == outer * (100 + 25), "per-window total 125")
  <: "ifelse-trace-ok"
}
bench()
