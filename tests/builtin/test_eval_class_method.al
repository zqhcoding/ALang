#!al
# Classes defined through eval/exec keep working method dispatch. The eval
# merge re-bases every code-table code index (instruction offsets, a class's
# methodTable, a method code's parentClassCodeIndex) before the flat dispatch
# mirrors are built from them; a stale methodTable sends an eval-defined
# method call into an unrelated callable.

# Class defined through eval: attribute init and this-method dispatch
eval("class Point { a = 3 function Sum() { return this.a * 2 } }")
p = Point()
assert(p.a == 3, "eval class attribute init")
assert(p.Sum() == 6, "eval class method dispatch")

# Method calling a sibling method of the same eval-defined class
eval("class Meter { base = 10 function Raw() { return this.base } function Twice() { return this.Raw() * 2 } }")
m = Meter()
assert(m.Raw() == 10, "eval class first method")
assert(m.Twice() == 20, "eval method calling a sibling method")

# Class defined through exec dispatches the same way
exec("class Box { v = 7 function Get() { return this.v } }")
b = Box()
assert(b.Get() == 7, "exec class method dispatch")

# A class defined by a later eval, after earlier evals grew the code table
eval("function Twice(n) { return n * 2 }")
assert(Twice(4) == 8, "eval function call inside eval code")
assert(Twice(21) == 42, "eval function call from the host")
eval("class Late { w = 5 function Get() { return this.w } }")
l = Late()
assert(l.Get() == 5, "class defined by a later eval")

# Instance created and used inside the eval'd code itself
r = eval("class Inside { k = 9 function Get() { return this.k } }\nInside().Get()")
assert(r == 9, "eval'd code instantiating its own class")

# Two eval-defined instances stay independent
p2 = Point()
p2.a = 30
assert(p.Sum() == 6, "first instance keeps its attribute")
assert(p2.Sum() == 60, "second instance carries its own attribute")

print("test_eval_class_method: PASS")
