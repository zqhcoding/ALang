#!al
# reload(name) recompiles an imported module and runs its body again against
# the existing namespace. The return value is that namespace. Definitions
# take effect. An assignment to an existing name takes effect only inside
# the re-run body and leaves the namespace at its previous value.
import json
import reload_helper as m

assert(len(m.marks) == 1, "the import ran the body once, got " + str(len(m.marks)))
m.loads = 5

ns = reload("reload_helper")
assert(str(type(ns)) == "module", "reload returns the module namespace, got " + str(type(ns)))
assert(ns.Value() == 42, "the returned namespace carries the module functions")
assert(m.loads == 5, "an assignment to an existing name leaves the namespace value, got " + str(m.loads))
assert(len(m.marks) == 1, "the append after the assignment touched the value of this run only")
ns.tag = 7
assert(m.tag == 7, "the return value is the same namespace object as the import binding")

function TryReload(name) {
    msg = ""
    try {
        reload(name)
        msg = "ok"
    } catch e {
        msg = str(e)
    }
    return msg
}

assert(TryReload("no_such_module").contains("is not loaded"), "a module that was not imported is rejected")
import fs
assert(TryReload("fs").contains("is not loaded"), "a native module is rejected, got: " + TryReload("fs"))
assert(TryReload("test_reload_spec").contains("is not loaded"), "the entry script is rejected")
