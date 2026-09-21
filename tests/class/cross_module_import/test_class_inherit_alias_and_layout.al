# Audit coverage: cross-module inheritance corner cases.
# 1. Base imported under a DIFFERENT alias than its defining class name
#    (import lib.Renamed as Base + class Child(Base)).
# 2. Inherited generator method on a subclass instance (isGenerator must
#    survive module load and the method-table link).
# 3. Flat-attribute layout divergence: multi-inheritance where the child's
#    attribute order differs from the parent's (B before A, plus an own attr),
#    so inherited methods reading this.<attr> rely on the flat-index remap.

import class_inherit_alias_lib.Renamed as Base
import class_inherit_alias_lib.A as A
import class_inherit_alias_lib2.B as B

# Alias-named base: attributes and methods inherit under the alias.
class Child(Base) {}
c = Child()
assert(c.v == 5, "alias base: attr default")
assert(c.GetV() == 5, "alias base: inherited method")

# Inherited generator method.
total = 0
for x : c.Gen(3) {
    total = total + x
}
assert(total == 3, "inherited generator method")

# Layout divergence: B's attrs first, then A's, then the child's own.
class C(B, A) {
    z = 5
}
d = C()
assert(d.ReadY() == 2, "diverged layout: inherited method reads this.y")
assert(d.x == 1 && d.y == 2, "diverged layout: attr access")
assert(d.m == 3 && d.n == 4, "diverged layout: first parent attrs")
assert(d.z == 5, "diverged layout: own attr")

<: "Audit coverage passed\n"
