#!al
# The static pre-scan follows the whole import graph: a capability used
# three imports away is reported together with the file that uses it, a
# slash-form import resolves relative to the importing file, native modules
# are listed as native.load candidates, a dependency without source marks
# the manifest incomplete, and the scanned program is never executed.
import os
import fs
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
scratch = os.mkTmpDir()
real = fs.realpath(scratch)

fs.mkDir(real + "/sub")
fs.writeFile(real + "/scan_leaf.al", "import socket\nfunction Run() { socket.tcpConnect(\"127.0.0.1\", 1) }\n")
fs.writeFile(real + "/sub/scan_path_leaf.al", "import pty\npty.spawn([\"/bin/echo\"])\n")
fs.writeFile(real + "/scan_mid.al",
             "import scan_leaf\nimport sub/scan_path_leaf\nfunction Run() { scan_leaf.Run() }\n")
fs.writeFile(real + "/scan_entry.al",
             "import fs\nimport scan_mid\nfs.writeFile(\"" + real + "/scan_executed.txt\", \"x\")\nscan_mid.Run()\n")
fs.writeFile(real + "/scan_missing.al", "import no_such_module_zz\n")

r = os.popen(%"{bin} --capability-scan {real}/scan_entry.al")
assert(r.find("\"net.connect\"") >= 0, "a capability three imports away must be reported: " + r)
assert(r.find("\"run.spawn\"") >= 0, "a slash-form import must be followed: " + r)
assert(r.find("\"fs.write\"") >= 0, "the entry file capabilities must be reported: " + r)
assert(r.find("scan_leaf.al") >= 0, "the native module list must name the importing file: " + r)
assert(r.find("\"socket\"") >= 0, "socket must be listed as a native module: " + r)
assert(r.find("\"complete\":true") >= 0, "a fully resolved graph is complete: " + r)
assert(!fs.exists(real + "/scan_executed.txt"), "the scan must not execute the program")

m = os.popen(%"{bin} --capability-scan {real}/scan_missing.al")
assert(m.find("\"complete\":false") >= 0, "a missing dependency makes the manifest incomplete: " + m)
assert(m.find("unresolved-dependency") >= 0, "the missing dependency must be reported as a risk: " + m)
assert(m.find("no_such_module_zz") >= 0, "the missing dependency must be named: " + m)

fs.removeTree(scratch)
<: "PASS: capability scan follows the transitive import graph"
