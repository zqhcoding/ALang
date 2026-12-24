#!al
# Guard: a module written in plain C11 loads and runs through the module API.
# The C module registers with the row table and the entry macro, builds a
# container through the generic protocol, and reports a failure through
# RaiseError as a typed exception.

import c_probe_mod

assert(c_probe_mod.cAdd(2, 3) == 5, %"C module function call, got: {c_probe_mod.cAdd(2, 3)}")
assert(c_probe_mod.cVersion() == 1, %"the C module reads the API version, got: {c_probe_mod.cVersion()}")

pair = c_probe_mod.cPair("a", 7)
assert(len(pair) == 2, %"C module builds a list of two elements, got: {len(pair)}")
assert(pair[0] == "a", %"first element survives the round trip, got: {pair[0]}")
assert(pair[1] == 7, %"second element survives the round trip, got: {pair[1]}")

rejected = false
try {
  c_probe_mod.cAdd(1, "x")
} catch e {
  rejected = true
  assert(%"{e}".contains("two integers"), %"the C module's error text, got: {e}")
}
assert(rejected, "a C module reports a failure as a catchable exception")

<: "PASS: a C11 module loads and runs through the module API"
