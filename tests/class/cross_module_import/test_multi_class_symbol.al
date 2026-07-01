# Test: import multiple class symbols from the same module, instantiate each

import multi_class_mod.ClassA
import multi_class_mod.ClassB
import multi_class_mod.ClassC

a = ClassA()
a.Set(42)
assert(a.Get() == 42, "ClassA symbol import")

b = ClassB()
b.Set("world")
assert(b.Get() == "world", "ClassB symbol import")

c = ClassC()
c.Add(100)
assert(c.Sum() == 100, "ClassC symbol import")

<: "All multi-class symbol import tests passed\n"
