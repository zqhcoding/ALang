# Test: import module with multiple classes, instantiate each via module.Class()

import multi_class_mod

a = multi_class_mod.ClassA()
a.Set(10)
assert(a.Get() == 10, "ClassA direct module instantiation")

b = multi_class_mod.ClassB()
b.Set("hello")
assert(b.Get() == "hello", "ClassB direct module instantiation")

c = multi_class_mod.ClassC()
c.Add(5)
c.Add(7)
assert(c.Sum() == 12, "ClassC direct module instantiation")

<: "All multi-class direct module instantiation tests passed\n"
