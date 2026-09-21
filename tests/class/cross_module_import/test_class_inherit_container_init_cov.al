# Coverage for cross-module subclassing of parents whose attribute initializers
# are non-literal (void / list / dict literals), extending the repro in
# test_class_inherit_container_init.al with:
#   - non-empty list/dict literals (LoadConst remap inside the copied segment)
#   - a 3-module inheritance chain (test -> lib2 -> lib)
#   - subclass overriding an inherited container attribute
#   - named / positional construction-site overrides
#   - direct construction of an imported class with container attributes

import class_inherit_container_init_cov_lib.CovBase as CovBase
import class_inherit_container_init_cov_lib as lib
import class_inherit_container_init_cov_lib2 as lib2

# 1. Direct construction of an imported class with container attributes.
d = lib.CovBase()
assert(len(d.nums) == 3, "direct: list len")
assert(d.nums[2] == 3, "direct: list element")
assert(d.mapping["b"] == 2, "direct: dict entry")
assert(d.payload == void, "direct: void attr")

# 2. Same-module subclass of a container-initialized parent, instantiated
# from this module (parent module's own bytecode path).
m = lib.CovMiddle()
assert(m.Total() == 7, "same-module subclass totals")

# 3. 3-module chain: CovTop (this module's import) -> CovMiddle (lib2) ->
# CovBase (lib). Every layer must carry the container initializers.
c = lib2.CovTop()
assert(len(c.nums) == 3, "chain: list len")
assert(c.nums[0] == 1, "chain: list first")
assert(c.mapping["a"] == 1, "chain: dict entry")
assert(len(c.tags) == 2, "chain: second container")
assert(c.payload == void, "chain: void attr")
assert(c.ChainTotal() == 8, "chain: methods across layers")

# 4. Subclass overrides an inherited container attribute: the child's own
# default must win over the copied parent segment.
class CovOverride(CovBase) {
    nums = [9]
}
o = CovOverride()
assert(len(o.nums) == 1, "override: len")
assert(o.nums[0] == 9, "override: value")
assert(len(o.mapping) == 2, "override: sibling attrs keep parent defaults")

# 5. Named-argument override at the construction site.
n = lib2.CovTop(nums=[7, 8])
assert(len(n.nums) == 2, "named: len")
assert(n.nums[1] == 8, "named: value")
assert(n.mapping["a"] == 1, "named: other attrs inherit")

# 6. Positional-argument override at the construction site.
p = lib2.CovTop([5])
assert(len(p.nums) == 1, "positional: len")
assert(p.nums[0] == 5, "positional: value")

<: "All cross-module container-initializer coverage cases passed\n"
