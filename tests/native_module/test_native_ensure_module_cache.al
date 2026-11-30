#!al
# Guard: the module-api EnsureNativeModuleLoaded wrapper must not consume
# the namespace's cache unit on the cache-hit path. Every wrapper call
# balances one returned reference; the hit path therefore hands back a
# real unit. The probe triggers the on-demand load of the json module twice
# through the wrapper, then uses the module normally - the second wrapper
# call used to free the cached namespace and left the module cache and the
# GC root walk dangling over freed memory.
import api_probe_mod
import json

api_probe_mod.ensureModule("json")
api_probe_mod.ensureModule("json")
api_probe_mod.ensureModule("json")

# The module must still be alive and functional after the repeated loads.
r = json.parse("[1, 2, 3]")
assert(r.len == 3 && r[0] == 1 && r[2] == 3, %"json must stay usable after repeated on-demand loads, got: {r}")

# Collection pressure over the (still cached) namespace: the GC root walk
# must not touch freed memory.
gc_collect_cycles = 0
while gc_collect_cycles < 3 {
  json.parse(%"{gc_collect_cycles}")
  gc_collect_cycles = gc_collect_cycles + 1
}

<: "PASS: native module on-demand load cache contract"
