#!al
# §13.7: Coroutine with net.sleep integration
import net
function f() {
  net.sleep(5)
  return 99
}
c = co f()
assert(c.result == 99)
<: "PASS: §13.7 coroutine net integration\n"
