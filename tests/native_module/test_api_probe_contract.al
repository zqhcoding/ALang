#!al
# Positive pins for the native-module value/call contract (handshake through call contract):
#   - ABI version is visible to the module (handshake probe), and the struct
#     sizes of the core table and the domain tables match the module's header
#   - MakeObject + SetAttr round-trips attributes into ALang
#   - container consumption route: ListAppend inside a native call mutates the
#     caller's list (documented 21.4 exception)
#   - MakeFunction + CallFunction invoke ALang callbacks; results are valid
#     across GC churn (retainer set, 21.8)
#   - RetainObject parks an object across heavy GC churn; ReleaseObject hands
#     it back alive (21.8)
#   - MakeNativeIterator drives for-in
#   - Make* values that never reach the VM are reclaimed by the call-end sweep
#     (no crash; leak behavior is verified by the ASan/LSan gate, not here)

import api_probe_mod as probe

# -- 1. ABI handshake ----------------------------------------------------------
assert(probe.version() == 1, %"module must see LANG_MODULE_API_VERSION, got {probe.version()}")

# -- 1b. struct sizes ------------------------------------------------------------
# The core table and every domain table carry the structSize the VM filled
# in. A module built from the same header sees its own sizeof for each.
assert(probe.structSizesMatch(), "structSize of the core table and the domain tables must match the module's header")

# -- 2. object round-trip -------------------------------------------------------
obj = probe.objRoundtrip()
assert(obj.name == "probe", %"object attr .name must round-trip, got {obj.name}")
assert(obj.age == 33, %"object attr .age must round-trip, got {obj.age}")

# -- 3. container consumption route ---------------------------------------------
lst = [1]
probe.listConsume(lst)
assert(str(lst) == "[1, pushed-by-native]", %"ListAppend consumption route, got {lst}")

# -- 4. CallFunction retainer set ------------------------------------------------
sum = probe.callCb(function(x) {
  return x * 10
})
assert(sum == 30, %"CallFunction must sum callback results, got {sum}")

# -- 5. CallFunction result across GC churn --------------------------------------
big = probe.cbIntoGcChurn(function(n) {
  acc = []
  for i : range(n) {
    acc.append(%"item-{i}")
  }
  return %"churn-done-{n}"
})
assert(big == "churn-done-5000", %"string result must survive GC churn, got {big[0:20]}...")

# -- 6. RetainObject / ReleaseObject lifecycle ------------------------------------
probe.holdObject()
for i : range(50) {
  junk = []
  junk.append([i, %"x-{i}"])
}
assert(str(probe.heldAttr()) == "held", "retained object must stay alive across GC churn")
released = probe.releaseHeld()
assert(released.tag == "held", "released object must come back alive")

# -- 7. native iterator drives for-in ----------------------------------------------
got = []
for x : probe.makeIter(3) {
  got.append(x)
}
assert(str(got) == "[0, 1, 2, 3]", %"MakeNativeIterator must drive for-in, got {got}")

# -- 8. unconsumed Make* values: sweep reclaims them (no crash) --------------------
probe.makeUnconsumed()
churn = []
for i : range(100) {
  churn.append(%"gc-pressure-{i}")
}
assert(len(churn) == 100, "sanity after unconsumed Make* churn")

<: "PASS: native value/call contract"
