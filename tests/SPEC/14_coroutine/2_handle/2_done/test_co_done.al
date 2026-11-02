#!al
# SPEC 14.2.2: .done returns true after .result completes
function F() {
  return 42
}
c = co F()
r = c.result
assert(c.done)
<: "PASS: §14.2.2 coroutine .done\n"
