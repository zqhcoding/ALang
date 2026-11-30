#!al
# Guard: a native METHOD call must not leave its receiver in the api
# struct's namespaceObj. The chained-call shape (receiver dies right after
# the call) used to leave a dangling receiver behind: the next
# namespace-level call on the same thread read the freed receiver or hung
# its registry state on the wrong object. After a method call on a dropped
# temporary, a namespace-level call must see the module's own namespace.
import testNativeMod
import gc

# Name-receiver method call (the InstCallMethod shape that writes
# namespaceObj) on a temporary whose only holder is dropped right after.
holder = testNativeMod.make_peek_obj()
o = holder.obj
o.peekNs()
holder.obj = void
o = void
gc.collect("full")

# The checker runs through the namespace-level DoCall path (extracted
# callable): dispatch does not touch namespaceObj, so the read observes
# exactly what the previous method call left behind.
check = testNativeMod.ns_peek_ok
assert(check() == 1,
       "namespace-level call after a dropped method receiver must see the module namespace")

# Chained shape: the holder itself is the temporary; the receiver name
# rebinds to a fresh object each round.
check = testNativeMod.ns_peek_ok
for i : range(20) {
  h = testNativeMod.make_peek_obj()
  recv = h.obj
  recv.peekNs()
  h = void
  recv = void
  assert(check() == 1, %"iteration {i}: stale namespaceObj after method call")
}
gc.collect("full")
assert(check() == 1, "stale namespaceObj after the churn round")

<: "PASS: namespace-obj restore contract"
