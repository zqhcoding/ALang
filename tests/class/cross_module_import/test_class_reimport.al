# Test: re-importing the same class multiple times is idempotent

import multi_class_mod.ClassA
import multi_class_mod.ClassA
import multi_class_mod.ClassA

a = ClassA()
a.Set(1)
assert(a.Get() == 1, "first re-import works")

b = ClassA()
b.Set(2)
assert(b.Get() == 2, "second re-import works")

# Re-import via module access after symbol import
import multi_class_mod
c = multi_class_mod.ClassA()
c.Set(3)
assert(c.Get() == 3, "module access after symbol re-import works")

<: "All class re-import tests passed\n"
