#!al
# SPEC 20.9: the capability runtime API -- query reports the verdict,
# revoke narrows irreversibly (ungated runs included), unknown names throw.
import capability
import fs
import os
import path
import sys

dir = path.dirName(sys.argv[0])

assert(capability.query("fs.write", dir) == true, "ungated fs.write must be granted")
assert(capability.query("eval") == true, "ungated eval must be granted")
assert(capability.request("run.spawn") == true, "ungated request must be granted")

capability.revoke("fs.write", dir)
assert(capability.query("fs.write", dir) == false, "revoked fs.write must query false")
try {
  fs.writeFile(dir + "/revoked_probe.txt", "x")
  assert(false, "revoked fs.write must deny the write")
} catch e : CapabilityError {
  assert(e.capability == "fs.write", %"wrong capability: {e.capability}")
}
assert(capability.request("fs.write", dir) == false, "request must not resurrect a revoke")
try {
  capability.query("totally.bogus")
  assert(false, "unknown capability must throw")
} catch e : ValueError {
}
<: "PASS: §20.9 capability api"
