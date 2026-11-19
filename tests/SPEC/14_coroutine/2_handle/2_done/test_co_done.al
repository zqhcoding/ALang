#!al
# .done returns true after .result completes
function F() {
  return 42
}
c = co F()
r = c.result
assert(c.done)
<: "PASS: coroutine .done\n"
