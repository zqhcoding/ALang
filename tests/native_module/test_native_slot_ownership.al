#!al
# Guard: module-api slot ownership contract.
# 1. CallModuleFunction borrows the caller's argument array: the same array
#    passed twice must both land (the call path consumes its argument slots,
#    so the callee hands deep copies - the pre-fix shape freed the caller's
#    Make* buffers on the first call and the reuse read freed memory).
# 2. FreeFunction after the Set store consumed the ref must be skipped, not
#    double-released.
import api_probe_mod
import json

# 1: same array twice through CallModuleFunction (string argument built
# inside the module, reused across both calls).
ok = api_probe_mod.callModuleSameArray()
assert(ok == 1, %"CallModuleFunction with a reused argument array must succeed, got: {ok}")

# The json module must still be healthy after the deep-copy calls.
r = json.parse("41")
assert(r == 41, %"json must stay usable, got: {r}")

# 2: the Set store consumes the function ref; FreeFunction afterwards is skipped
# (both releases inside the probe go through the freed-set guard).
api_probe_mod.freeFunctionAfterSetAttr(function(x) {
  return x + 1
})

# The VM is still functional: a plain call round.
s = 0
for i : range(50) {
  s = s + i
}
assert(s == 1225, %"the script must continue normally, got: {s}")

<: "PASS: module-api slot ownership contract"
