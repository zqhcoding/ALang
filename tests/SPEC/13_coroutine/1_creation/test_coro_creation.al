#!al
# §13.1: co keyword creates coroutine, .result blocks for return value
function add(a, b) {
  return a + b
}
c = co add(3, 4)
assert(c.result == 7)
<: "PASS: §13.1 coroutine creation\n"
