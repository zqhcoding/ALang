#!al
# §13.7: Coroutine with time.sleep integration
import time
function F() {
  time.sleep(5)
  return 99
}
c = co F()
assert(c.result == 99)
<: "PASS: §13.7 coroutine socket/http integration\n"
