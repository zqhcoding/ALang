#!al
# Guard: --tmp-root confines the temporary API family under the configured
# root; --bytecode-cache-dir redirects cache writes and disable never writes
# any .alc file.
import os
import sys
import fs
import path

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

bin = SysExec()
dir = EntryDir()
nullTarget = sys.platform == "windows" ? "NUL" : "/dev/null"
outputDiscard = sys.platform == "windows" ? " >NUL 2>&1" : " >/dev/null 2>&1"
scratch = os.mkTmpDir()
tmpRoot = scratch + "/alt_root"
child = dir + "/tmp_cache_child.al"
code = os.system("\"" + bin + "\" --tmp-root=\"" + tmpRoot + "\" \"" + child + "\"")
assert(code == 0, "tmp-root child failed: " + str(code))
entries = fs.listDir(tmpRoot)
assert(entries.len >= 1, "mkTmpDir did not create an entry under tmp-root")

work = scratch + "/work"
fs.mkDir(work)
cacheScript = work + "/cache_child.al"
fs.writeFile(cacheScript, "import fs\nfs.writeFile(\"" + nullTarget + "\", \"\")\n")
cacheRoot = scratch + "/alc_root"
rc = os.system("\"" + bin + "\" --bytecode-cache-dir=\"" + cacheRoot + "\" \"" + cacheScript + "\"" +
               outputDiscard)
assert(rc == 0, "cache-redirect run failed: " + str(rc))
assert(fs.exists(cacheRoot + "/cache_child.alc"), "redirected cache file missing")
assert(!fs.exists(work + "/.alc"), "source tree .alc directory must stay empty under redirect")

cacheRoot2 = scratch + "/disabled_root"
rc2 = os.system("\"" + bin + "\" --bytecode-cache=disable --bytecode-cache-dir=\"" + cacheRoot2 + "\" \"" +
                cacheScript + "\"" + outputDiscard)
assert(rc2 == 0, "cache-disable run failed: " + str(rc2))
assert(!fs.exists(cacheRoot2 + "/cache_child.alc"), "cache disable must not write .alc")
assert(!fs.exists(work + "/.alc"), "cache disable must not write into source tree")
print("PASS cli tmp/cache roots")
