#!al
# SPEC 14.1: co keyword creates coroutine, .result blocks for return value
function Add(a, b) {
  return a + b
}
c = co Add(3, 4)
assert(c.result == 7)
<: "PASS: §14.1 coroutine creation\n"
