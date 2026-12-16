#!al
# Guard: reload accepts a .al source file path next to the canonical module
# name, and every canonical name form keeps working. Covered contracts:
# - an absolute path, a relative path (resolved against the working
#   directory), and a canonical name with '/' separators all reload;
# - a module imported across '..' reloads by its encoded canonical id
#   (__alc_parent_dir__/...), by the literal '..' import name, and by path;
# - a module found on the module search path (AL_MODULE_PATH) reloads by
#   path - the previous implementation recorded no source for those;
# - new code takes effect after each reload and state is preserved;
# - a path that matches no loaded module raises, and the entry script stays
#   rejected.
#
# Fixtures are generated in a scratch directory next to this test and
# removed in the finally block; the scenarios run in a child interpreter.

import fs
import os
import path
import sys

binName = "al"
if sys.platform == "windows" {
    binName = "al.exe"
}
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin", binName)
assert(fs.isFile(exe), "interpreter not found at " + exe)

scratch = path.resolve(path.join(path.dirName(sys.argv[0]), ".tmp_hot_reload_path_" + str(os.pid())))

libV1 = 'version = 1
function Compute(x) {
    return x * 2
}
'
libV2 = 'version = 2
function Compute(x) {
    return x * 7
}
'
deepV1 = 'tag = "v1"
function Label() {
    return "deep-one"
}
'
deepV2 = 'tag = "v2"
function Label() {
    return "deep-two"
}
'
plugV1 = 'kind = "plug-v1"
'
plugV2 = 'kind = "plug-v2"
'

driver = 'import fs
import os
import path
import sys

here = path.dirName(sys.argv[0])
os.chDir(here)

import lib
import sub/deep as deep
import ../ext/plug as plug

# --- the plain entry-dir module, in every form
m = reload("lib")
assert(m.version == 1 && m.Compute(10) == 20, "canonical bare name reloads")
m = reload("lib.al")
assert(m.version == 1, "a path with a .al suffix reloads")
m = reload(path.join(here, "lib.al"))
assert(m.version == 1, "an absolute path reloads")

# --- new code takes effect and state is preserved
fs.copyFile(path.join(here, "versions", "lib_v2.al"), path.join(here, "lib.al"))
m = reload(path.join(here, "lib.al"))
assert(m.Compute(10) == 70, "the reloaded code takes effect")
assert(m.version == 1, "an assignment to an existing name leaves the namespace value, got " + str(m.version))
lib.counter = 5
m = reload("lib")
assert(lib.counter == 5, "existing names keep their values across reloads")

# --- the canonical name with a slash separator still works (regression:
#     every name containing a separator used to be misread as a path)
m = reload("sub/deep")
assert(m.Label() == "deep-one", "a canonical id with a separator reloads")

# --- the parent-dir module: encoded id, literal import name, and path
m = reload("__alc_parent_dir__/ext/plug")
assert(m.kind == "plug-v1", "the encoded canonical id reloads")
m = reload("../ext/plug")
assert(m.kind == "plug-v1", "the literal .. import name reloads")
m = reload(path.join(here, "..", "ext", "plug.al"))
assert(m.kind == "plug-v1", "the .. module reloads by absolute path")

# --- the module found on the module search path
m = reload(os.getEnv("AL_PLUG_PATH"))
assert(m.kind == "plug-v1", "an AL_MODULE_PATH module reloads by path")
# the import spelling resolves the same way an import of that name would:
# entry file directory first, then the module search path
m = reload("plug")
assert(m.kind == "plug-v1", "an AL_MODULE_PATH module reloads by its import spelling")

# --- new code in the subdirectory module
fs.copyFile(path.join(here, "versions", "deep_v2.al"), path.join(here, "sub", "deep.al"))
m = reload("sub/deep")
assert(m.Label() == "deep-two", "the subdirectory module reloads to the new revision")
assert(m.tag == "v1", "the existing name keeps its value, got " + str(m.tag))

# --- rejections
function TryReload(arg) {
    msg = ""
    try {
        reload(arg)
        msg = "ok"
    } catch e {
        msg = str(e)
    }
    return msg
}
assert(TryReload("definitely/not/a/module.al").contains("no loaded module matches source path"),
       "a path that matches no loaded module is rejected")
assert(TryReload(path.join(here, "driver.al")).contains("no loaded module matches source path") ||
       TryReload(path.join(here, "driver.al")).contains("the entry module cannot be hot-reloaded"),
       "the entry script path stays rejected")

print("HOTRELOAD-PATH-OK")
'

if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
fs.mkDir(path.join(scratch, "entry"))
fs.mkDir(path.join(scratch, "entry", "versions"))
fs.mkDir(path.join(scratch, "entry", "sub"))
fs.mkDir(path.join(scratch, "ext"))
try {
    fs.writeFile(path.join(scratch, "entry", "versions", "lib_v2.al"), libV2)
    fs.writeFile(path.join(scratch, "entry", "versions", "deep_v2.al"), deepV2)
    fs.writeFile(path.join(scratch, "entry", "lib.al"), libV1)
    fs.writeFile(path.join(scratch, "entry", "sub", "deep.al"), deepV1)
    fs.writeFile(path.join(scratch, "ext", "plug.al"), plugV1)
    fs.writeFile(path.join(scratch, "entry", "driver.al"), driver)
    os.setEnv("AL_MODULE_PATH", path.join(scratch, "ext"))
    os.setEnv("AL_PLUG_PATH", path.join(scratch, "ext", "plug.al"))
    out = os.popen("\"" + exe + "\" \"" + path.join(scratch, "entry", "driver.al") + "\" 2>&1", "r")
    assert(out.contains("HOTRELOAD-PATH-OK"), "hot reload by path driver failed:\n" + out)
} finally {
    fs.removeTree(scratch)
}
<: "PASS hot reload by path"
