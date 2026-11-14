# Spec 17.1.2 (lifecycle and finalizers): __finalize runs once at eager
# destruction; finalizer exceptions do not escape.
# TODO: mismatch - spec says a user-class __finalize method runs at eager
# destruction; the implementation's CallFinalizer resolves __finalize
# through the attrs hash only (the native-handle registration path), so a
# class METHOD finalizer never fires. Committed red until implemented.
import gc
order = []
class Res {
  function __finalize() {
    order.append("finalized")
  }
}
r = Res()
r = 0
assert(len(order) == 1 && order[0] == "finalized", %"finalize at eager death: {order}")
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
