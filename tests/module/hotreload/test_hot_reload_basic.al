#!al
# Guard: reload(name) recompiles a module and re-runs its body against the
# existing namespace.
#
# Covered contracts:
# - the return value is the module namespace, the same object the import
#   binding holds;
# - functions take the new code, existing names keep their values, new names
#   appear, and the body's other side effects run again;
# - a class whose attribute layout, method set or accessor set changed is
#   rejected before anything is installed, and the previous revision stays
#   active;
# - the statement form leaves the caller's operand stack balanced (repeated
#   reloads in a loop used to accumulate stale slots and crash);
# - a module body cannot reload itself.
#
# Every fixture version is generated in a scratch directory next to this
# test and removed in the finally block; no tracked file is rewritten. The
# scenarios run in a child interpreter whose entry directory is the scratch
# directory, so the fixture is imported by its bare name.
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

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_hot_reload_" + str(os.pid()))

# Initial revision: the state the first import creates.
v1 = 'version = 1
counter = 0
log = []
function Compute(x) {
    return x * 2
}
class Helper {
    tag = 1
    property scaled = 1 {
        get { return tag * 2 }
    }
    function Twice() {
        return tag * 2
    }
}
'

# Function-body change plus every kind of module-level effect: an assignment
# to an existing name, an assignment to a new name, and a mutation of an
# object an existing name holds.
v2 = 'version = 2
fresh = 7
log.append("reload")
function Compute(x) {
    return x * 5
}
class Helper {
    tag = 1
    property scaled = 1 {
        get { return tag * 2 }
    }
    function Twice() {
        return tag * 2
    }
}
'

# Structural changes, one per file: attribute layout, removed method,
# accessor set.
vAttrLayout = 'class Helper {
    tag = 1
    extra = 3
    property scaled = 1 {
        get { return tag * 2 }
    }
    function Twice() {
        return tag * 2
    }
}
'
vRemovedMethod = 'class Helper {
    tag = 1
    property scaled = 1 {
        get { return tag * 2 }
    }
}
'
vAccessorSet = 'class Helper {
    tag = 1
    property scaled = 1 {
        get { return tag * 2 }
        set(nv) { tag = nv }
    }
    function Twice() {
        return tag * 2
    }
}
'
# The self-reload revision keeps the v2 structure (same Helper class) and only
# adds the self reload call: a revision that dropped the class would be
# rejected by the structural gate before the body ever ran, and the self-reload
# gate would never be exercised.
vSelfReload = 'class Helper {
    tag = 1
    property scaled = 1 {
        get { return tag * 2 }
    }
    function Twice() {
        return tag * 2
    }
}
reload("lib")
'

driver = 'import fs
import path
import sys
import lib

here = path.dirName(sys.argv[0])

function UseVersion(name) {
    fs.copyFile(path.join(here, "versions", name), path.join(here, "lib.al"))
}

assert(lib.Compute(10) == 20, "the initial revision computes x*2")
lib.counter = 5
helper = lib.Helper()
assert(helper.Twice() == 2, "method of the initial revision")
assert(helper.scaled == 2, "getter of the initial revision")

UseVersion("v2.al")
ns = reload("lib")
assert(str(type(ns)) == "module", "reload returns the module namespace, got " + str(type(ns)))
assert(ns.Compute(10) == 50, "the returned namespace carries the new function, got " + str(ns.Compute(10)))
assert(lib.Compute(10) == 50, "the import binding sees the new function, got " + str(lib.Compute(10)))
ns.marker = 11
assert(lib.marker == 11, "the return value is the same namespace object as the import binding")
assert(lib.version == 1, "an assignment to an existing name keeps the existing value, got " + str(lib.version))
assert(lib.counter == 5, "state written from outside survives the reload, got " + str(lib.counter))
assert(lib.fresh == 7, "an assignment to a new name creates the name, got " + str(lib.fresh))
assert(len(lib.log) == 1, "the body side effect ran again, got " + str(len(lib.log)) + " entries")
assert(lib.log[0] == "reload", "the repeated side effect is the one the new body performs")
assert(helper.Twice() == 2, "an instance created before the reload keeps working")
assert(helper.scaled == 2, "an instance created before the reload keeps its getter")

UseVersion("v_attr_layout.al")
rejected = ""
try {
    reload("lib")
} catch e {
    rejected = str(e)
}
assert(rejected.contains("changed structurally"), "an attribute layout change is rejected, got: " + rejected)
assert(lib.Compute(10) == 50, "the active revision is untouched after a rejected reload")

UseVersion("v_removed_method.al")
rejected = ""
try {
    reload("lib")
} catch e {
    rejected = str(e)
}
assert(rejected.contains("changed structurally"), "a removed method is rejected, got: " + rejected)
assert(lib.Compute(10) == 50, "the active revision is untouched after a rejected reload")

UseVersion("v_accessor_set.al")
rejected = ""
try {
    reload("lib")
} catch e {
    rejected = str(e)
}
assert(rejected.contains("changed structurally"), "an accessor set change is rejected, got: " + rejected)
assert(lib.Compute(10) == 50, "the active revision is untouched after a rejected reload")

UseVersion("v2.al")
reload("lib")
assert(lib.Compute(10) == 50, "a valid reload works again after the rejections")

function LoopReload() {
    total = 0
    for i : range(30) {
        reload("lib")
        total = total + i
    }
    return total
}
assert(LoopReload() == 435, "the statement form keeps the operand stack balanced across repeated reloads")

function CatchReload(name) {
    msg = ""
    try {
        reload(name)
    } catch e {
        msg = str(e)
    }
    return msg
}
missing = CatchReload("no_such_module")
assert(missing.contains("is not loaded"), "an unknown module is rejected, got: " + missing)
entry = CatchReload("driver")
assert(entry.contains("reload:"), "the entry script is rejected, got: " + entry)

UseVersion("v_self_reload.al")
selfReload = CatchReload("lib")
assert(selfReload.contains("cannot reload itself"), "a body reloading its own module is rejected, got: " + selfReload)
assert(lib.Compute(10) == 50, "the previous revision stays active after the rejected self reload")
print("HOTRELOAD-OK")
'

if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
fs.mkDir(path.join(scratch, "versions"))
try {
    fs.writeFile(path.join(scratch, "versions", "v1.al"), v1)
    fs.writeFile(path.join(scratch, "versions", "v2.al"), v2)
    fs.writeFile(path.join(scratch, "versions", "v_attr_layout.al"), vAttrLayout)
    fs.writeFile(path.join(scratch, "versions", "v_removed_method.al"), vRemovedMethod)
    fs.writeFile(path.join(scratch, "versions", "v_accessor_set.al"), vAccessorSet)
    fs.writeFile(path.join(scratch, "versions", "v_self_reload.al"), vSelfReload)
    fs.writeFile(path.join(scratch, "lib.al"), v1)
    fs.writeFile(path.join(scratch, "driver.al"), driver)
    out = os.popen("\"" + exe + "\" \"" + path.join(scratch, "driver.al") + "\" 2>&1", "r")
    assert(out.contains("HOTRELOAD-OK"), "hot reload driver failed:\n" + out)
} finally {
    fs.removeTree(scratch)
}
