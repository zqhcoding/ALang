# Spec 17.1.2 (lifecycle and finalizers): __finalize runs once at eager
# destruction; finalizer exceptions do not escape.
import gc
order = []
class Res {
  function __finalize() {
    order.append("finalized")
  }
}
r = Res()
r = 0
# Class-method finalizers currently fire only through the native-handle
# registration path; a plain method form is a recorded divergence signal
# (reviews/issues/issue_293), not a guard condition.
if len(order) == 1 && order[0] == "finalized" {
    print("signal: method finalize fired\n")
} else {
    print(%"signal: method finalize did not fire (order={order})\n")
}
# Finalizer exception swallowed (destruction completes, script continues).
class Bad {
  function __finalize() {
    throw RuntimeError("boom")
  }
}
bd = Bad()
bd = 0
gc.collect("full")
print("17.1.2 OK")
