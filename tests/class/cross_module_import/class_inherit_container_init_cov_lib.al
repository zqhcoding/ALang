# Parents with non-literal (container / void) attribute initializers for the
# cross-module inheritance coverage test (test_class_inherit_container_init_cov.al).
#
# Non-empty literals matter beyond the empty {} / [] repro shapes: copying the
# parent's init bytecode into the subclass must also remap LoadConst operands
# for element values (1, 2, 3, "a", "b", ...).

class CovBase {
    nums = [1, 2, 3]
    mapping = {"a": 1, "b": 2}
    tags = ["x", "y"]
    payload = void
}

# Same-module subclass instantiated through the importing module: the parent's
# initializer bytecode runs in this module's own class code.
class CovMiddle(CovBase) {
    function Total() {
        return len(this.nums) + len(this.mapping) + len(this.tags)
    }
}
