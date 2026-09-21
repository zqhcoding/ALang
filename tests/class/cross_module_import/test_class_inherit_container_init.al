# Bug repro: subclass construction fails when the parent class declares
# attributes initialized with void, dict or list literals and the subclass
# lives in another module (parent imported as a bare class symbol).
#
# Observed, at the subclass constructor call in this file:
#   symbol 'items' not found in class attributes
#     c = ChildList()
#         ^~~~
#   (same message shape for dict / void initializers and for every subclass
#   defined here; scalar-initialized parents subclass fine cross-module, and
#   container-initialized parents subclass fine when the subclass lives in
#   the parent's own module).
#
# Expected: attribute initializers are inherited exactly like scalar ones
# (SPEC 7.9.1: child instances carry parent attributes; the initializer
# type must not matter).

import class_inherit_container_init_lib.ParentList as ParentList
import class_inherit_container_init_lib.ParentDict as ParentDict
import class_inherit_container_init_lib.ParentVoid as ParentVoid
import class_inherit_container_init_lib.ParentScalar as ParentScalar
import class_inherit_container_init_lib as lib

# Control 1: scalar-initialized parent attr, subclass instantiated
# cross-module -- works.
c_scalar = lib.LocalChildScalar()
assert(c_scalar.flag == false, "scalar parent attr inherits cross-module")

# Control 2: container-initialized parents subclassed in their own module --
# construction from here works too.
l = lib.LocalChildList()
assert(l.Total() == 0, "same-module subclass of container parent works")

# Trigger 1: list-initialized parent attr, subclass defined in this module.
class ChildList(ParentList) {
    function Total() {
        return len(this.items)
    }
}
c_list = ChildList()
assert(len(c_list.items) == 0, "list-initialized parent attr inherits")

# Trigger 2: dict-initialized parent attr, subclass defined in this module.
class ChildDict(ParentDict) {
    function Size() {
        return len(this.mapping)
    }
}
c_dict = ChildDict()
assert(len(c_dict.mapping) == 0, "dict-initialized parent attr inherits")

# Trigger 3: void-initialized parent attr, subclass defined in this module.
class ChildVoid(ParentVoid) {
    function IsEmpty() {
        return this.payload == void
    }
}
c_void = ChildVoid()
assert(c_void.IsEmpty(), "void-initialized parent attr inherits")

# Control 3: scalar-initialized parent attr, subclass defined in this
# module -- works.
class ChildScalar(ParentScalar) {
    function Flag() {
        return this.flag
    }
}
c_s = ChildScalar()
assert(c_s.Flag() == false, "scalar parent attr subclasses cross-module")

<: "All cross-module subclass container-initializer cases passed\n"
