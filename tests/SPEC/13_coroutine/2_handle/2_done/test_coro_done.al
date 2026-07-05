#!al
# §13.2.2: .done returns true after .result completes
function F() {
  return 42
}
c = co F()
r = c.result
assert(c.done == true)
<: "PASS: §13.2.2 coroutine .done\n"
