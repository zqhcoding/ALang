#!al
# Section 15.2 (reload): the source-file path form. reload accepts a .al
# source file path next to the canonical module name; relative paths resolve
# against the working directory; a canonical id that contains '/' separators
# still resolves as a name. The helper module lives in a subdirectory so the
# canonical id carries a separator.

import fs
import os
import path
import sys

import reload_path_sub/helper as m

here = path.dirName(sys.argv[0])
helperAbs = path.join(here, "reload_path_sub", "helper.al")

ns = reload("reload_path_sub/helper")
assert(str(type(ns)) == "module", "a canonical id with a separator reloads by name")
assert(ns.Tag() == "one", "the reloaded namespace carries the helper functions")

ns = reload(helperAbs)
assert(ns.Tag() == "one", "an absolute source path reloads")

savedCwd = os.getCwd()
try {
    os.chDir(here)
    ns = reload("reload_path_sub/helper.al")
    assert(ns.Tag() == "one", "a relative source path resolves against the working directory")
} finally {
    os.chDir(savedCwd)
}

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
assert(TryReload("no/such/module.al").contains("no loaded module matches source path"),
       "a path that matches no loaded module is rejected")
assert(TryReload("no_such_module").contains("is not loaded"), "an unknown bare name stays rejected")

<: "PASS reload path form"
