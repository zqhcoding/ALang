#!al
# §13.6: Exception in coroutine propagates to .result caller
function Risky() {
  x = 10 / 0
}
c = co Risky()
ok = false
try {
  c.result
} catch e {
  ok = true
}
assert(ok)
<: "PASS: §13.6 coroutine exception\n"
