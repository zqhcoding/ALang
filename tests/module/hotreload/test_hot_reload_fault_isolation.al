#!al
# Guard: a reload whose module body throws leaves the previous revision in
# charge, and the rollback touches only the module that was reloaded.
#
# Covered contracts:
# - the fault propagates to the caller as a catchable exception;
# - the namespace keeps its pre-reload attributes and takes none of the
#   attributes the faulted body created (atomicity);
# - the module stays importable afterwards: a plain import returns the
#   namespace of the previous revision (a rollback must not mark the module
#   as failed);
# - the source-path mapping of every other module survives the rollback, so
#   a module loaded after the reloaded one can still be reloaded;
# - the namespace reference the reload frame holds is released exactly once:
#   after the binding of a successful reload's caller dies, a later import
#   still finds a live namespace.
#
# Every fixture is generated in a scratch directory next to this test and
# removed in the finally block. The scenarios run in a child interpreter
# whose entry directory is the scratch directory.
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

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_hot_reload_fault_" + str(os.pid()))

alphaV1 = 'counter = 0
function Compute(x) {
    return x * 2
}
'
# Faulting revision: re-binds an existing name, adds an attribute, defines a
# new function, then throws.
alphaFault = 'counter = 99
leak = 1
function Compute(x) {
    return x * 7
}
throw "alpha boom"
'
betaV1 = 'function Compute(x) {
    return x * 10
}
'
betaV2 = 'function Compute(x) {
    return x * 100
}
'
soloV1 = 'function Value() {
    return 2
}
'
soloV2 = 'function Value() {
    return 3
}
'

driver = 'import fs
import path
import sys
import alpha
import beta

here = path.dirName(sys.argv[0])

alpha.counter = 5
assert(alpha.Compute(1) == 2, "alpha initial revision")
assert(beta.Compute(1) == 10, "beta initial revision")

fs.copyFile(path.join(here, "versions", "alpha_fault.al"), path.join(here, "alpha.al"))
caught = ""
try {
    reload("alpha")
} catch e {
    caught = str(e)
}
assert(caught.contains("alpha boom"), "the body fault propagates to the caller, got: " + caught)
assert(alpha.Compute(1) == 2, "the previous revision stays authoritative, got " + str(alpha.Compute(1)))
assert(alpha.counter == 5, "state written before the reload is kept, got " + str(alpha.counter))
assert(hasattr(alpha, "leak") == false, "an attribute created by the faulted body must not survive the rollback")

function ImportAgain() {
    import alpha as again
    return again.Compute(1)
}
assert(ImportAgain() == 2, "a plain import works after the rollback")

fs.copyFile(path.join(here, "versions", "beta_v2.al"), path.join(here, "beta.al"))
reload("beta")
assert(beta.Compute(1) == 100, "a module loaded after alpha still finds its source after the rollback, got " + str(beta.Compute(1)))

function SoloTouch() {
    import solo as m
    reload("solo")
    return m.Value()
}
fs.copyFile(path.join(here, "versions", "solo_v2.al"), path.join(here, "solo.al"))
assert(SoloTouch() == 3, "the reload inside the function installed the new function")

# Replace the memory the dropped namespace occupied before reading it again
# through a fresh import.
bag = []
for i : range(300) {
    bag.append([i, "x" + str(i)])
}
bag = 0

function SoloRead() {
    import solo as m
    return m.Value()
}
assert(SoloRead() == 3, "the namespace outlives the function binding that reloaded it")
print("HOTRELOAD-FAULT-OK")
'

if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
fs.mkDir(path.join(scratch, "versions"))
try {
    fs.writeFile(path.join(scratch, "versions", "alpha_fault.al"), alphaFault)
    fs.writeFile(path.join(scratch, "versions", "beta_v2.al"), betaV2)
    fs.writeFile(path.join(scratch, "versions", "solo_v2.al"), soloV2)
    fs.writeFile(path.join(scratch, "alpha.al"), alphaV1)
    fs.writeFile(path.join(scratch, "beta.al"), betaV1)
    fs.writeFile(path.join(scratch, "solo.al"), soloV1)
    fs.writeFile(path.join(scratch, "driver.al"), driver)
    out = os.popen("\"" + exe + "\" \"" + path.join(scratch, "driver.al") + "\" 2>&1", "r")
    assert(out.contains("HOTRELOAD-FAULT-OK"), "hot reload fault isolation driver failed:\n" + out)
} finally {
    fs.removeTree(scratch)
}
