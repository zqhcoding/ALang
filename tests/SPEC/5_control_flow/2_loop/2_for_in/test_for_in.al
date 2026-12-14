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
# Per-iteration binding: closures created in an iteration capture that iteration's value
# Per-iteration closure capture (function-level loops); module-level closures
# read the live global view instead.
function CaptureReversed() {
  captured = []
  for x : ~arr {
    captured.append(function() { return x })
  }
  return captured
}
_captured = CaptureReversed()
assert(_captured[0]() == 3 && _captured[2]() == 1, "per-iteration closure capture")
# The element name goes out of scope at loop exit
perIteration = 0
for y : arr {
  perIteration = y
}
assert(perIteration == 3, "last iteration value visible inside the loop body")
# A closure defined inside the loop captures the binding of its iteration
function CaptureForward() {
  iterations = []
  for n : [7, 8, 9] {
    iterations.append(function() { return n })
  }
  return iterations
}
_iterations = CaptureForward()
assert(_iterations[0]() == 7 && _iterations[1]() == 8 && _iterations[2]() == 9, "per-iteration closure values")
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
