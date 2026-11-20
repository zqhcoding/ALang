#!al
# Probe fixture: a runtime capability.revoke narrows a CLI grant mid-run --
# the fs write door closes even though --allow-fs granted it at startup,
# while the reads the same flag granted keep working.
# usage: al flags_probe_fs_revoke.al <read|write> <target-path>
import capability
import fs
import sys

mode = sys.argv[1]
target = sys.argv[2]
capability.revoke("fs.write")
try {
  if mode == "read" {
    fs.readFile(target)
  } else {
    fs.writeFile(target, "x")
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
}
