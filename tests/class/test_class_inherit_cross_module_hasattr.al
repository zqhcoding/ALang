#!al
# Reproduction: methods inherited across the module boundary do not resolve
# the way the same-module inheritance does.
#
# Observed (two facets, both on a fresh uncached run):
#   1. A subclass defined in an imported module extends an imported parent:
#      the inherited method CALLS correctly, but hasattr(instance, "M")
#      returns false.
#   2. A subclass defined in the ENTRY script extends an imported parent:
#      hasattr returns false AND the inherited method call raises
#      AttributeError ("class 'Sub' has no method 'M'").
#
# Expected: the spec (7.9) states cross-module inheritance is identical to
# same-module inheritance, the method resolution (7.8.1) covers inherited
# methods, and hasattr resolves the same storage as the attribute access.
# Same-module inheritance satisfies all three; the cross-module cases
# above do not.
import hasattr_cross_module_inherit_lib.Base

class ModuleSub(Base) {
}

class EntrySub(Base) {
}

s1 = ModuleSub()
assert(hasattr(s1, "M"), "FAILED: hasattr false for a method inherited across the module boundary")
assert(s1.M() == 1, "FAILED: the module-subclass inherited call returned the wrong value")

s2 = EntrySub()
assert(hasattr(s2, "M"), "FAILED: hasattr false for a method inherited by an entry-script subclass")
assert(s2.M() == 1, "FAILED: the entry-script subclass cannot dispatch the imported parent's method")
<: "PASS: cross-module inherited methods resolve and report through hasattr\n"
