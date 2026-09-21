# Middle layer of the module-context coverage chain: CtxMiddle subclasses
# CtxBase (cross-module from this file's perspective) and adds its own
# namespace call. CtxLeaf in the driver subclasses CtxMiddle cross-module
# again, so the base-class link must resolve through two levels.

import class_inherit_module_ctx_lib.CtxBase as CtxBase
import class_inherit_module_ctx_helper as helper

class CtxMiddle(CtxBase) {
    function ViaMiddle() {
        return helper.Title("middle")
    }
}
