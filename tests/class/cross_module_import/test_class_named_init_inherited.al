# Coverage: named-argument construction on a cross-module subclass. Inherited
# attributes not provided at the call site must fall back to the parent's
# initializer (scalar constant, container segment, or init bytecode), per
# SPEC 7.9.1. Bare inherited attributes (no initializer anywhere) still
# require an explicit value.

import class_inherit_container_init_cov_lib.CovBase as CovBase
import class_inherit_module_fn_lib.P as P

class NamedChild(CovBase) {}
n = NamedChild(nums=[9], payload=void)
assert(n.nums.len == 1 && n.nums[0] == 9, "named: provided container overrides")
assert(n.mapping["a"] == 1, "named: inherited dict default applies")
assert(n.tags.len == 2, "named: inherited list default applies")
assert(n.payload == void, "named: explicit void accepted")

n2 = NamedChild()
assert(n2.nums.len == 3, "named-style empty call: all inherited defaults apply")

class FnChild(P) {}
f = FnChild()
assert(f.F() == P().F(), "fnlib: inherited method runs on subclass instance")

<: "Named-arg cross-module subclass construction cases passed\n"
