# Library for the cross-module initializer guiding-error test
# (test_class_inherit_container_init_fnref_error.al).
# The attribute initializer calls a module-local function, so the copied init
# segment would need a CallDirect into this module's code -- rejected with a
# guiding compile error at the subclass definition.

function MakeDefaults() {
    return [1, 2]
}

class FnRefBase {
    data = MakeDefaults()
}
