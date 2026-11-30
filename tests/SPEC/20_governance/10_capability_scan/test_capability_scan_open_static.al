#!al
# The static pre-scan mirrors the gate's capability vocabulary: fs.open is
# authorized by MODE at runtime, so the scan (which cannot see the argument)
# reports both fs.read and fs.write for it; http.staticFile is a local-file
# read (fs.read) and performs no network I/O, so it must not surface as
# net.connect.
import os
import fs
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

# 1) open with a write mode: both capabilities present in the manifest.
script1 = dir + "/scan_open_child.al"
fs.writeFile(script1, "import fs\nfs.open(\"/tmp/x.bin\", \"w\")\n")
r = os.popen(%"{bin} --capability-scan {script1}")
assert(r.find("\"fs.read\"") >= 0 && r.find("\"fs.write\"") >= 0, %"open must report both capabilities, got: {r}")

# 2) staticFile only: fs.read present, net.connect absent.
script2 = dir + "/scan_static_child.al"
fs.writeFile(script2, "import http\nprint(http.staticFile({\"path\": \"/a.txt\"}, \"/tmp\"))\n")
r = os.popen(%"{bin} --capability-scan {script2}")
assert(r.find("\"fs.read\"") >= 0, %"staticFile must report fs.read, got: {r}")
assert(r.find("net.connect") < 0, %"staticFile must not report net.connect, got: {r}")

# 3) readFile keeps its plain fs.read mapping.
script3 = dir + "/scan_read_child.al"
fs.writeFile(script3, "import fs\nfs.readFile(\"/tmp/x.txt\")\n")
r = os.popen(%"{bin} --capability-scan {script3}")
assert(r.find("\"fs.read\"") >= 0, %"readFile must report fs.read, got: {r}")

# 4) The os-module path ops the gate judges as fs.write scan as fs.write
#    (chDir and chmod move/change filesystem state).
script4 = dir + "/scan_ospath_child.al"
fs.writeFile(script4, "import os\nos.chDir(\"/tmp\")\nos.chmod(\"/tmp/x.txt\", 384)\n")
r = os.popen(%"{bin} --capability-scan {script4}")
assert(r.find("\"fs.write\"") >= 0, %"os.chDir/os.chmod must report fs.write, got: {r}")
assert(r.find("net.connect") < 0, %"os path ops must not report net, got: {r}")

fs.removeFile(script1)
fs.removeFile(script2)
fs.removeFile(script3)
fs.removeFile(script4)

<: "PASS: capability scan open/staticFile mapping"
