#!al
# §13.6: Exception in coroutine propagates to .result caller
function risky() {
  x = 10 / 0
}
c = co risky()
ok = false
try {
  c.result
} catch e {
  ok = true
}
assert(ok)
<: "PASS: §13.6 coroutine exception\n"
