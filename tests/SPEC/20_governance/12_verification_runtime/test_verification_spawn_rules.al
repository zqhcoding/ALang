#!al
# Restricted spawn: the executable rules decide before creation and denial
# raises CapabilityError; spawnProcess argv carries arguments only with the
# empty list as the no-argument call; lifecycle events cover the managed
# child.
import os
import sys
import fs
import json
import gov_util

if sys.platform == "windows" {
  <: "SKIP: verification spawn rules on Windows"
} else {
  bin = gov_util.SysExec()
  dir = gov_util.EntryDir()
  scratch = os.mkTmpDir()
  script = scratch + "/spawn.al"
  fs.writeFile(script,
               "import os\n" +
               "h = os.spawnProcess(\"/bin/echo\", [])\n" +
               "assert(h.wait() == 0, \"no-argument spawn must run\")\n" +
               "try {\n" +
               "  os.spawnProcess(\"/bin/sh\", [])\n" +
               "  assert(false, \"non-allowed executable must be refused\")\n" +
               "} catch e : CapabilityError {\n" +
               "}\n")
  r = os.popen(%"{bin} --permission --allow-run=/bin/echo --event-fd=1 {script} 2>/dev/null")
  assert(r.find("capability_denied") >= 0, "spawn denial must emit an event: " + r)
  assert(r.find("\"capability\":\"run.spawn\"") >= 0, "denial must name run.spawn: " + r)
  assert(r.find("\"type\":\"process_spawn\"") >= 0, "allowed spawn must emit process_spawn: " + r)
  assert(r.find("\"type\":\"process_exit\"") >= 0, "managed exit must emit process_exit: " + r)

  fs.removeTree(scratch)
  <: "PASS: verification spawn rules"
}
