#!al
arr = [1, 2, 3]
sum = 0
for x : arr {
  sum = sum + x
}
assert(sum == 6)
rev = []
for x : ~arr {
  rev.append(x)
}
assert(rev[0] == 3 && rev[2] == 1)
# Per-round binding: closures created in a round capture that round's value
# Per-round closure capture (function-level loops); module-level closures
# read the live global view instead.
function CaptureReversed() {
  captured = []
  for x : ~arr {
    captured.append(function() { return x })
  }
  return captured
}
_captured = CaptureReversed()
assert(_captured[0]() == 3 && _captured[2]() == 1, "per-round closure capture")
# The element name dies at loop exit; re-declaring works per round
perRound = 0
for y : arr {
  perRound = y
}
assert(perRound == 3, "last round value visible inside the loop body")
# A closure defined inside the loop captures that round's binding
function CaptureForward() {
  rounds = []
  for n : [7, 8, 9] {
    rounds.append(function() { return n })
  }
  return rounds
}
_rounds = CaptureForward()
assert(_rounds[0]() == 7 && _rounds[1]() == 8 && _rounds[2]() == 9, "per-round closure values")
# An element named like an imported module namespace shadows it only inside
# the loop body; after the loop the namespace is restored
import path
function SlashAfterLoop() {
  last = void
  for path : ["a.al", "b.al"] {
    if last == void {
      last = path
    }
  }
  return [last, path.toSlash("/x/y")]
}
_r = SlashAfterLoop()
assert(_r[0] == "a.al", "in-loop element must shadow module namespace")
assert(_r[1] == "/x/y", "module namespace must be restored after loop")
# An element named like a built-in shadows the intrinsic from the loop on
# (module-level binding rule), and the iterator expression still evaluates
# against the pre-loop binding: `sorted` below first calls the built-in.
sortedSeen = []
for sorted : sorted([3, 1, 2]) {
  sortedSeen.append(sorted)
}
assert(sortedSeen[0] == 1 && sortedSeen[1] == 2 && sortedSeen[2] == 3, "in-loop element must shadow the builtin")
<: "PASS: for-in loop\n"
