#!al
# Sandbox orchestration fails closed: a missing or unparsable policy file
# aborts startup before the script runs, an unexpressible constraint (a
# malformed display value; the loopback mode on backends that cannot scope
# networking to the loopback) fails with its diagnostic.
import os
import fs
import gov_util
import sys

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
child = dir + "/sandbox_child.al"

missing = os.system(%"{bin} --sandbox-os=/tmp/alang_no_such_policy.json {child} >/dev/null 2>&1")
assert(missing != 0, "missing sandbox policy must fail closed")

scratch = os.mkTmpDir()
badPath = scratch + "/bad.json"
bad = os.system(%"{bin} --sandbox-os={badPath} {child} >/dev/null 2>&1")
assert(bad != 0, "unparsable sandbox policy must fail closed")

# Unexpressible constraints fail closed before any backend probe, so these
# hold on every host: a malformed display value and, on the platforms whose
# backend cannot scope networking to the loopback, the loopback mode itself.
displayPath = scratch + "/display.json"
fs.writeFile(displayPath,
             "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch +
             "\"]},\"net\":\"none\",\"display\":\"yes\"}")
displayBad = os.system(%"{bin} --sandbox-os={displayPath} {child} >/dev/null 2>&1")
assert(displayBad != 0, "a non-bool display value must fail closed")

if sys.platform == "linux" || sys.platform == "windows" {
  loopPath = scratch + "/loop.json"
  fs.writeFile(loopPath,
               "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch + "\"]},\"net\":\"loopback\"}")
  loop = os.popen(%"{bin} --sandbox-os={loopPath} {child} 2>&1")
  if sys.platform == "linux" {
    assert(loop.find("cannot scope TCP rules to the loopback") >= 0,
           "loopback mode must fail closed on Linux: {loop}")
  } else {
    assert(loop.find("cannot grant loopback access") >= 0, "loopback mode must fail closed on Windows: {loop}")
  }
}

fs.removeTree(scratch)
<: "PASS: verification sandbox fail closed"
