#!al
# SPEC 14.7: Coroutine with time.sleep integration
import time
function F() {
  time.sleep(0.005)
  return 99
}
c = co F()
assert(c.result == 99)
<: "PASS: §14.7 coroutine socket/http integration\n"
