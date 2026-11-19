#!al
# SPEC 20.10: the static pre-scan maps module-qualified calls onto the gate
# vocabulary and never executes the script.
import os
import fs
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

script = dir + "/scan_child.al"
fs.writeFile(script, "import fs\nimport os\n\nfs.readFile(\"/etc/hostname\")\nos.system(\"echo\")\n")

r = os.popen(%"{bin} --capability-scan {script}")
assert(r.find("\"fs.read\"") >= 0, %"fs.read missing, got: {r}")
assert(r.find("\"run.spawn\"") >= 0, %"run.spawn missing, got: {r}")
fs.removeFile(script)
<: "PASS: §20.10 capability scan"
