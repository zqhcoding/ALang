#!al
# Fault injection returns the configured system error at the matching call
# point, keeps other calls working, and emits fault_injected distinct from
# CapabilityError.
import os
import sys
import fs
import gov_util

if sys.platform == "windows" {
  <: "SKIP: verification fault inject on Windows"
} else {
  bin = gov_util.SysExec()
  dir = gov_util.EntryDir()
  scratch = os.mkTmpDir()
  child = scratch + "/fault_child.al"
  fs.writeFile(child,
               "import fs\nimport sys\n" +
               "try {\n" +
               "  fs.writeFile(sys.argv[1], \"x\")\n" +
               "  assert(false, \"injected fault must fail the write\")\n" +
               "} catch e : OSError {\n" +
               "  assert(str(e.errno) == \"28\", \"injected errno mismatch: \" + str(e.errno))\n" +
               "}\n" +
               "fs.writeFile(sys.argv[2], \"y\")\n")
  okPath = scratch + "/ok.txt"
  faultPath = scratch + "/fault.txt"
  r = os.popen(%"{bin} --fault-inject=fs.write:{faultPath}:28:1 --event-fd=1 {child} {faultPath} {okPath} 2>/dev/null")
  assert(r.find("\"type\":\"fault_injected\"") >= 0, "fault_injected event missing: " + r)
  assert(fs.exists(okPath), "non-injected call must succeed")
  assert(!fs.exists(faultPath), "injected call must not touch the target")

  fs.removeTree(scratch)
  <: "PASS: verification fault inject"
}
