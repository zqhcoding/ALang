#!al
# §13.2.2: .done returns true after .result completes
function f() {
  return 42
}
c = co f()
r = c.result
assert(c.done == true)
<: "PASS: §13.2.2 coroutine .done\n"
