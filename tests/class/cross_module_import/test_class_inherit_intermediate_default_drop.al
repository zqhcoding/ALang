# Bug repro: a same-module grandchild of a cross-module base loses the
# base's void and list attribute initializers at construction.
#
# Layout: ParentVoid / ParentList / ParentScalar live in the lib module.
# Intermediate subclasses them in THIS module, and Grandchild subclasses
# Intermediate in this module too.
#
# Observed, at the grandchild construction in this file:
#   initializer must provide value for attribute 'payload'
#     (class 'GrandVoid' has no default value)
#   (same message shape for the list initializer)
#
# Controls that already work:
#   - direct cross-module child: void and list defaults inherited
#   - same-module grandchild over a scalar-initialized base: inherited
#   - grandchild chain where every link is cross-module: void/list
#     defaults survive (separate driver in this directory)
#
# Expected (SPEC 7.9.1): attribute initializers are inherited along the
# chain regardless of written form -- scalar literals, void and list/dict
# literals follow the same rule -- so the same-module grandchild must
# construct with the cross-module base defaults.

import class_inherit_intermediate_default_lib.ParentVoid as ParentVoid
import class_inherit_intermediate_default_lib.ParentList as ParentList
import class_inherit_intermediate_default_lib.ParentScalar as ParentScalar
import class_inherit_intermediate_default_lib as lib

# Control 1: direct cross-module child of a void-initialized base.
class ChildVoid(ParentVoid) {
    function IsEmpty() {
        return this.payload == void
    }
}
assert(ChildVoid().IsEmpty(), "direct cross-module child inherits void default")

# Control 2: direct cross-module child of a list-initialized base.
class ChildList(ParentList) {
    function Total() {
        return len(this.items)
    }
}
assert(ChildList().Total() == 0, "direct cross-module child inherits list default")

# Control 3: same-module grandchild over a scalar-initialized base.
class MidScalar(ParentScalar) {
}
class GrandScalar(MidScalar) {
}
assert(GrandScalar().flag == false, "same-module grandchild inherits scalar default")

# Control 4: same-module subclass inside the lib module itself.
assert(lib.LocalChildVoid().HasPayload(), "lib-local subclass inherits void default")

# Trigger 1: same-module grandchild over the void-initialized base.
class MidVoid(ParentVoid) {
}
class GrandVoid(MidVoid) {
}
assert(GrandVoid().payload == void, "same-module grandchild inherits void default")

# Trigger 2: same-module grandchild over the list-initialized base.
class MidList(ParentList) {
    function Total() {
        return len(this.items)
    }
}
class GrandList(MidList) {
}
assert(GrandList().Total() == 0, "same-module grandchild inherits list default")

<: "All same-module-intermediate initializer-drop cases passed\n"
