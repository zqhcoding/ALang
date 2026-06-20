#!al
# §13.2.1: .result blocks and returns value
function f() {
  return 42
}
c = co f()
assert(c.result == 42)
<: "PASS: §13.2.1 coroutine .result\n"
