#!al
# Probe fixture for the fs capability flags: performs one fs operation
# selected by argv and reports OK or the gate denial.
# usage: al flags_probe_fs.al <read|write> <target-path>
import fs
import sys

mode = sys.argv[1]
target = sys.argv[2]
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
