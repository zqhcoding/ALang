# Helper namespace for the inherited-method module-context coverage test
# (test_class_inherit_module_ctx.al). A plain source module: the namespace
# call resolution inside inherited method bodies must go through the DEFINING
# module's imports, not the caller's.

function Title(s) {
    return "T:" + s
}
