#!al
# Guard: inside a function, an attribute read whose attribute name equals an
# imported module name (obj.style) must not flip later references to that
# module into a phantom local slot. Before the fix the second style.Obj /
# style.BorderSpec / style.helper reference compiled to LoadLocal of a
# never-written frame slot and failed at runtime with
# "TypeError: expected object slot for LoadAttr, got: str" (or silently read
# frame garbage when the residual slot value happened to be an object).
# Intended: module references keep resolving to the module namespace object.

import style

function AttrReadThenInstantiate() {
    obj = style.Obj()
    x = obj.style
    o2 = style.Obj()
    assert(o2.style == "")
    return x
}

function AttrReadThenKwInstantiate() {
    child = style.BorderSpec()
    s = child.style
    c2 = style.BorderSpec(top=false)
    assert(c2.top == false)
    assert(s == "")
    return c2
}

function AttrReadThenModuleFunc() {
    obj = style.Obj()
    x = obj.style
    assert(style.helper(2) == 4)
    return x
}

function BareModuleRefAfterAttrRead() {
    obj = style.Obj()
    x = obj.style
    ns = style
    o2 = ns.Obj()
    assert(o2.style == "")
    return x
}

function ModuleFuncAfterModuleFunc() {
    n1 = style.helper(1)
    n2 = style.helper(2)
    assert(n1 == 2)
    assert(n2 == 4)
    return n2
}

# Top-level sequence stays correct.
o3 = style.Obj()
y = o3.style
o4 = style.Obj()
assert(o4.style == "")

assert(AttrReadThenInstantiate() == "")
assert(AttrReadThenKwInstantiate().style == "")
assert(AttrReadThenModuleFunc() == "")
assert(BareModuleRefAfterAttrRead() == "")
assert(ModuleFuncAfterModuleFunc() == 4)

<: "PASS: module name/attribute name collision scope guard"
