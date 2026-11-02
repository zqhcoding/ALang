#!al
# SPEC 14.2.1: .result blocks and returns value
function F() {
  return 42
}
c = co F()
assert(c.result == 42)
<: "PASS: §14.2.1 coroutine .result\n"
