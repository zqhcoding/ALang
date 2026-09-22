# Matrix lib: one base class per attribute-initializer form, plus a method
# doing a module-namespace call, so every chain shape in the matrix driver
# (test_class_inherit_matrix.al) exercises every written form.

scalarBool = false
scalarInt = 7
scalarStr = "base"

class MBool {
    vb = false
}

class MVoid {
    vv = void
}

class MList {
    vl = [1, 2]
}

class MDict {
    vd = {"k": 1}
}

class MSet {
    vs = set(1)
}

class MScalar {
    si = 7
    ss = "base"
}

class MMethod {
    tag = "m"

    function ViaNamespace() {
        return "ns:" + this.tag
    }
}

class MBare {
    required
}
