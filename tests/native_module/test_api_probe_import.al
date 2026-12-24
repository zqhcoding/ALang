#!al
# Guard: the Import entry hands a native module the namespace of any module.
# A native module loads on demand, a loaded source module resolves to the
# namespace the VM initialized, and Get reaches constants and functions of
# both. A module that cannot load leaves a pending ImportError.

import api_probe_mod
import import_helper

# A native module loads on demand.
status = api_probe_mod.importModule("json")
assert(status == 0, %"Import loads a native module on demand, status: {status}")

# A source module the VM already loaded resolves to its namespace.
status = api_probe_mod.importModule("import_helper")
assert(status == 0, %"Import resolves a loaded source module, status: {status}")
assert(api_probe_mod.importGet("import_helper", "HELPER_VALUE") == 21, "Import and Get reach a module constant")
assert(api_probe_mod.importCall("import_helper", "HelperDouble", 8) == 16, "Import, Get and Call run a module function")

# A native module's export works the same way.
parsed = api_probe_mod.importCall("json", "parse", "[1, 2, 3]")
assert(len(parsed) == 3, %"Import, Get and Call reach a native module function, got: {parsed}")

# A module that cannot load reports a pending ImportError.
status = api_probe_mod.importModule("no_such_module_for_the_import_guard")
assert(status == 4, %"a missing module yields LANG_EXCEPTION_PENDING, got: {status}")
typeName = api_probe_mod.importPendingType()
assert(typeName == "ImportError", %"the pending report of a failed Import, got: {typeName}")

<: "PASS: Import reaches native and source modules and reports a missing one"
