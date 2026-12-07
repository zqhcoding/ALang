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
# Element variable keeps its final value after the loop
assert(x == 1, "element must keep last iterated value after reversed loop")
for y : arr {
}
assert(y == 3, "element must keep final value after loop")
# A closure defined inside the loop captures the element slot: calling it
# later yields the last iterated value
saved = void
for n : [7, 8, 9] {
  function GetN() {
    return n
  }
  saved = GetN
}
assert(saved() == 9, "in-loop closure must see last element value")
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
assert(sorted == 3, "element binding must keep last iterated value")
<: "PASS: for-in loop\n"
