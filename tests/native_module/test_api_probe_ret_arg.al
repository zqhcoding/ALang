#!al
# Current-state pin for SPEC 22.4 violation shapes: a native function that
# returns args[i] DIRECTLY instead of routing through Make* factories.
#
# SPEC 22.4 says returning args[i] directly is prohibited (premature GC
# release / double-free). Empirically the VM's pointer-identity sweep handles
# the STRING/BYTES/FUNCTION round trip today (values arrive intact, no crash
# in release builds); ASan/LSan runs are the authority for the memory-safety
# side. This file pins the observable contract so a regression (crash or
# corrupted value) turns the suite red.
#
# Note: the pointer-identity defense means the violating module "works" --
# the pin documents that, it does not endorse the pattern.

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

<: "PASS: direct-return violation shapes pinned"
