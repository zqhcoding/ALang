# Test: assign cross-module class to local variable, then instantiate

import multi_class_mod

# Assign class to local variable, instantiate through it
LocalA = multi_class_mod.ClassA
a = LocalA()
a.Set(55)
assert(a.Get() == 55, "class assigned to local var and instantiated")

LocalC = multi_class_mod.ClassC
c = LocalC()
c.Add(20)
c.Add(30)
assert(c.Sum() == 50, "second class assigned to local var")

# Assign imported symbol class to another var
import multi_class_mod.ClassB
MyB = ClassB
b = MyB()
b.Set("assign")
assert(b.Get() == "assign", "symbol-imported class reassigned and instantiated")

<: "All class assign tests passed\n"
