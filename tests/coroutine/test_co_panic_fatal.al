# SPEC 13.6: a panic escaping a coroutine unrecovered kills the process
# (Go semantics) - it is NOT deliverable via .result.
import time

function Boom() {
  panic("coroutine panic")
}
c = co Boom()
time.sleep(0.05)
<: "unreachable"
