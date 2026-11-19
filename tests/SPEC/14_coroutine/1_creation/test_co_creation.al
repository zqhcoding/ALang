#!al
# co keyword creates coroutine, .result blocks for return value
function Add(a, b) {
  return a + b
}
c = co Add(3, 4)
assert(c.result == 7)
<: "PASS: coroutine creation\n"
