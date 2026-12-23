#!al
# --tmp-root confines the temporary API family under the configured root;
# --bytecode-cache-dir redirects the compile cache; --bytecode-cache=disable
# writes no .alc anywhere.
import os
import sys
import fs
import path
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
scratch = os.mkTmpDir()
tmpRoot = scratch + "/tmproot"
fs.mkDir(tmpRoot)
child = scratch + "/tmp_child.al"
fs.writeFile(child, "import os\nimport fs\n" +
                 "d = os.mkTmpDir(\"check_\")\n" +
                 "assert(d.find(\"tmproot\") >= 0, \"tmp entry outside configured root: \" + d)\n" +
                 "fs.writeFile(d + \"/a.txt\", \"ok\")\n" +
                 "assert(fs.readFile(d + \"/a.txt\") == \"ok\", \"tmp write did not round-trip\")\n" +
                 "try {\n" +
                 "  os.mkTmpDir(\"../escape\")\n" +
                 "  assert(false, \"path-separator prefix must be rejected\")\n" +
                 "} catch e : ValueError {\n" +
                 "}\n")

code = os.system(%"{bin} --tmp-root={tmpRoot} {child}")
assert(code == 0, "tmp-root child failed: " + str(code))

script = scratch + "/cache.al"
fs.writeFile(script, "print(\"cache\")\n")
cacheDir = scratch + "/cacheroot"
outputDiscard = sys.platform == "windows" ? " >NUL 2>&1" : " >/dev/null 2>&1"
code = os.system(%"{bin} --bytecode-cache-dir={cacheDir} {script}{outputDiscard}")
assert(code == 0, "cache-dir child failed: " + str(code))
assert(fs.exists(cacheDir), "bytecode cache must land in the configured directory")

code = os.system(%"{bin} --bytecode-cache=disable {script}{outputDiscard}")
assert(code == 0, "cache-disable child failed: " + str(code))

fs.removeTree(scratch)
<: "PASS: verification tmp and cache roots"
