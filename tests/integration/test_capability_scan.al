#!al
# `al --capability-scan` contract: the token-scan maps module-qualified
# calls onto the gate's capability vocabulary, follows sibling .al imports
# one level, and emits a JSON manifest (ai_safety_plan.md section 7.2).
import fs
import os
import cli_run_util

alBin = cli_run_util.SysExec()
dir = cli_run_util.EntryDir()

script = dir + "/cap_scan_fixture.al"
fs.writeFile(script, "import fs\nimport os\n\nfs.readFile(\"/etc/hostname\")\nos.system(\"echo\")\neval(\"1\")\nimport time\nimport cap_scan_helper\n\ncap_scan_helper.Touch(dir + \"/probe.txt\")\n")

r = os.popen(alBin + " --capability-scan " + script)
assert(r.find("\"fs.read\"") >= 0, %"fs.read missing, got: {r}")
assert(r.find("fs.readFile") >= 0, %"fs.read source missing, got: {r}")
assert(r.find("\"run.spawn\"") >= 0, %"run.spawn missing, got: {r}")
assert(r.find("os.system") >= 0, %"run.spawn source missing, got: {r}")
assert(r.find("\"eval\"") >= 0, %"eval missing, got: {r}")
# Sibling module followed: its fs.writeFile surfaces as fs.write.
assert(r.find("\"fs.write\"") >= 0, %"sibling fs.write missing, got: {r}")
# Import-only module without capability calls contributes nothing.
assert(r.find("time.sleep") < 0, %"capability-free module must not appear, got: {r}")

fs.removeFile(script)
print("PASS capability scan")
