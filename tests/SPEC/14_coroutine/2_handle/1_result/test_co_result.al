#!al
# .result blocks and returns value
function F() {
  return 42
}
c = co F()
assert(c.result == 42)
<: "PASS: coroutine .result\n"
