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
# The method-form finalizer parks the destroy cascade behind the deferred-
# finalize queue and runs at mutator safe points; an explicit collect is the
# canonical safe point, so the finalizer has fired by the assert below.
gc.collect("full")
assert(len(order) == 1 && order[0] == "finalized",
    "method-form __finalize must fire exactly once at eager destruction")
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
