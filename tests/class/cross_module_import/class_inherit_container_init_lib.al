# Parent classes for the cross-module container-initializer inheritance
# repro (test_class_inherit_container_init.al).
#
# Same-module subclasses of the container-initialized parents live here too:
# they instantiate fine inside this module, which isolates the defect to the
# cross-module subclass path.

class ParentList {
    items = []
}

class ParentDict {
    mapping = {}
}

class ParentVoid {
    payload = void
}

class ParentScalar {
    flag = false
}

# Same-module subclasses: the control group.
class LocalChildList(ParentList) {
    function Total() {
        return len(this.items)
    }
}

class LocalChildScalar(ParentScalar) {
    function Flag() {
        return this.flag
    }
}
