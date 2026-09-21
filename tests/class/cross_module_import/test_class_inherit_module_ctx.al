# Coverage: a subclass instance running inherited methods must resolve every
# module-level reference in those bodies through the DEFINING module's
# namespace (imports, module variables, compile-time direct calls), not the
# caller module's. Extends the repro in test_class_inherit_module_fn_call.al
# with all reference shapes, overrides, method-as-value access, coroutine
# methods, and a two-level cross-module inheritance chain.

import class_inherit_module_ctx_lib.CtxBase as CtxBase
import class_inherit_module_ctx_lib as lib
import class_inherit_module_ctx_lib2 as lib2
import class_inherit_module_ctx_lib2.CtxMiddle as CtxMiddle

# Parent-instance controls: the defining module context works natively.
b = lib.CtxBase()
assert(b.ViaNamespace() == "T:ctx", "parent: namespace call")
assert(b.ViaModuleVar() == "lib-greeting", "parent: module variable")
assert(b.ViaDirectCall() == "T:direct", "parent: compile-time direct call")
assert(b.ViaSibling() == "lib-greeting", "parent: sibling method")
assert(b.ChainValue() == "chain-base", "parent: attribute read")

# Cross-module subclass: every inherited method keeps the parent namespace.
class CtxChild(CtxBase) {
    function Overridden() {
        return "child"
    }

    function CallsInherited() {
        return this.ViaNamespace() + "/" + this.ViaDirectCall()
    }
}
c = CtxChild()
assert(c.ViaNamespace() == "T:ctx", "child: namespace call through parent module")
assert(c.ViaModuleVar() == "lib-greeting", "child: module variable through parent module")
assert(c.ViaDirectCall() == "T:direct", "child: compile-time direct call")
assert(c.ViaSibling() == "lib-greeting", "child: sibling method")
assert(c.ChainValue() == "chain-base", "child: inherited attribute read in method")
assert(c.Overridden() == "child", "child: own method")
assert(c.CallsInherited() == "T:ctx/T:direct", "child: this-based inherited calls")

# Two-level cross-module chain: CtxChild2 -> CtxMiddle (lib2) -> CtxBase (lib).
class CtxChild2(CtxMiddle) {
    function Everything() {
        return this.ViaNamespace() + "/" + this.ViaMiddle() + "/" + this.ViaDirectCall()
    }
}
c2 = lib2.CtxMiddle()
assert(c2.ViaNamespace() == "T:ctx", "middle: grandparent method")
assert(c2.ViaMiddle() == "T:middle", "middle: own namespace call")

c3 = CtxChild2()
assert(c3.ViaNamespace() == "T:ctx", "leaf: grandparent method")
assert(c3.ViaMiddle() == "T:middle", "leaf: parent method")
assert(c3.ViaDirectCall() == "T:direct", "leaf: grandparent compile-time direct call")
assert(c3.Everything() == "T:ctx/T:middle/T:direct", "leaf: mixed-depth inherited calls")

# Method accessed as a value keeps the defining module context (unbound
# method convention: the receiver is passed explicitly on call).
m = c.ViaNamespace
assert(m(c) == "T:ctx", "method as value: defining module namespace")

# Coroutine method call keeps the defining module context.
r = (co c.ViaNamespace()).result
assert(r == "T:ctx", "coroutine method: defining module namespace")

<: "All inherited-method module-context coverage cases passed\n"
