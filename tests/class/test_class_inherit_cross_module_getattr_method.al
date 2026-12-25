#!al
# Reproduction: getattr does not find a method inherited from a base class
# defined in another module, although the direct call and hasattr both
# resolve it.
#
# Observed (fresh uncached run): for an instance whose class extends a base
# class imported from another module, getattr(instance, "M") raises
# AttributeError ("class 'Sub' has no attribute 'M'"). The same lookup
# succeeds for a method declared on the instance's own class and for a
# field inherited from the imported base class. hasattr(instance, "M")
# returns true and instance.M() calls correctly. When the base class is
# declared in the same module as the subclass, getattr finds the inherited
# method.
#
# Expected: getattr resolves the same members as the attribute access and
# hasattr. The method resolution (spec 7.8.1) covers inherited methods and
# cross-module inheritance is identical to same-module inheritance (spec
# 7.9), so getattr(instance, "M") returns the method function for an
# inherited method whichever module declares the base class.
import getattr_cross_module_inherit_lib.Base
import getattr_cross_module_inherit_sub.Sub

class EntrySub(Base) {
    function Own() {
        return 2
    }
}

s1 = Sub()
assert(hasattr(s1, "M"), "FAILED: hasattr false for a method inherited across the module boundary")
assert(s1.M() == 1, "FAILED: the module-subclass inherited call returned the wrong value")
assert(getattr(s1, "M") != void, "FAILED: getattr misses the method inherited by a module subclass")

s2 = EntrySub()
assert(hasattr(s2, "M"), "FAILED: hasattr false for a method inherited by an entry-script subclass")
assert(s2.M() == 1, "FAILED: the entry-script subclass cannot dispatch the imported parent's method")
assert(getattr(s2, "Own") != void, "FAILED: getattr misses a method declared on the entry-script subclass")
assert(getattr(s2, "M") != void, "FAILED: getattr misses the method inherited by an entry-script subclass")
<: "PASS: getattr resolves methods inherited across the module boundary\n"
