# Parent classes for the same-module-intermediate initializer-drop repro
# (test_class_inherit_intermediate_default_drop.al).
#
# The base lives here (cross-module from the driver's perspective); the
# intermediate and grandchild subclasses live in the driver module, which is
# the common "app subclasses a framework class two levels deep" shape.

class ParentVoid {
    payload = void
}

class ParentList {
    items = []
}

class ParentScalar {
    flag = false
}

# Same-module subclasses inside this module: control group.
class LocalChildVoid(ParentVoid) {
    function HasPayload() {
        return this.payload == void
    }
}
