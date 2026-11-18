#!al
# capability runtime API contract (SPEC 27.9): query reports the verdict,
# request fails closed in gated runs, revoke irreversibly narrows -- and a
# revoke applies to ungated runs too (no --allow flag restores it).
import capability
import fs
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Ungated: everything granted; request reports ownership.
assert(capability.query("fs.write", ".") == true, "ungated fs.write must be granted")
assert(capability.query("eval") == true, "ungated eval must be granted")
assert(capability.request("run.spawn") == true, "ungated request must be granted")

# 2. Revoke narrows an ungated run: the deny wins without any gate flags.
capability.revoke("fs.write", dir)
assert(capability.query("fs.write", dir) == false, "revoked fs.write must query false")

try {
  fs.writeFile(dir + "/revoked_probe.txt", "x")
  assert(false, "revoked fs.write must deny the write")
} catch e : CapabilityError {
  assert(e.capability == "fs.write", %"wrong capability: {e.capability}")
}

# 3. Revoke is irreversible for the run.
assert(capability.request("fs.write", dir) == false, "request must not resurrect a revoked capability")

try {
  capability.query("totally.bogus")
  assert(false, "unknown capability must throw")
} catch e : ValueError {
}

print("PASS capability api")
