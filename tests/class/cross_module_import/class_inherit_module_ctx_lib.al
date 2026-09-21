# Library for the inherited-method module-context coverage test. Exercises
# every module-level reference shape a method body can contain:
#   - module-namespace function call (helper.Title)
#   - module-level variable read (greeting)
#   - same-module function call resolved at compile time (MakeLabel -> CallDirect)
#   - sibling method call (implicit this)
#   - inherited attribute read

import class_inherit_module_ctx_helper as helper

greeting = "lib-greeting"

function MakeLabel(name) {
    return helper.Title(name)
}

class CtxBase {
    tag = "base"

    function ViaNamespace() {
        return helper.Title("ctx")
    }

    function ViaModuleVar() {
        return greeting
    }

    function ViaDirectCall() {
        return MakeLabel("direct")
    }

    function ViaSibling() {
        return ViaModuleVar()
    }

    function ChainValue() {
        return "chain-" + tag
    }
}
