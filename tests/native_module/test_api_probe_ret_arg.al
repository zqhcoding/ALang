#!al
# Round-trip pin for direct argument returns: a native function that returns
# args[i] verbatim instead of routing through Make* factories.
#
# Under the borrow model a direct return is legal: object/iterator/function
# slots are call-scope borrows the VM self-references in the return conversion,
# and string/bytes staging is consumed exactly once behind a by-pointer release
# guard, so the return path and the argument sweep cannot double-free. This
# file pins the observable contract - values arrive intact - so a regression
# (crash or corrupted value) turns the suite red.

import api_probe_mod as probe

s = probe.retArgString("hello-from-args")
assert(s == "hello-from-args", %"direct-returned string must be intact, got {s}")
assert(len(s) == 15, %"direct-returned string must keep length, got {s}")

b = probe.retArgBytes(bytes("ABCD"))
assert(str(b) == "ABCD", %"direct-returned bytes must be intact, got {b}")
assert(len(b) == 4, %"direct-returned bytes must keep length, got {b}")

fn = probe.retArgFunction(function(x) {
  return x * 2
})
assert(fn(21) == 42, "direct-returned function must stay callable")

churn = []
for i : range(20) {
  churn.append(probe.retArgString(%"s-{i}"))
}
for i : range(20) {
  assert(churn[i] == %"s-{i}", "churned direct-return strings must stay intact")

}

<: "PASS: direct-arg-return round trips pinned"
