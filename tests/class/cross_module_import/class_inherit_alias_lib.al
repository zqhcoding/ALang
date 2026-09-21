# Library for the cross-module inheritance audit coverage test
# (test_class_inherit_alias_and_layout.al).
#
# Renamed: the class is imported under a DIFFERENT alias (Base) by the driver,
# so the compiler must translate the inheritance-site binding name to the
# defining class name when resolving the cross-module base.
# A: two attributes whose flat layout the driver deliberately diverges from
# (multi-inheritance with B declared first), plus a generator method.

class Renamed {
    v = 5

    function GetV() {
        return this.v
    }

    function Gen(n) {
        for i : range(n) {
            yield i
        }
    }
}

class A {
    x = 1
    y = 2

    function ReadY() {
        return this.y
    }
}
