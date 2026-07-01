# Test: import class with alias, instantiate via alias

import multi_class_mod.ClassA as A
import multi_class_mod.ClassB as B

a = A()
a.Set(77)
assert(a.Get() == 77, "aliased ClassA instantiation")

b = B()
b.Set("alias")
assert(b.Get() == "alias", "aliased ClassB instantiation")

# Alias via module namespace
import multi_class_mod as mod
c = mod.ClassC()
c.Add(30)
assert(c.Sum() == 30, "aliased module + direct class access")

<: "All class with alias tests passed\n"
