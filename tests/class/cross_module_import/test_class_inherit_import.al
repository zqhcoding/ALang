import class_inherit_import_lib as lib

# Test 1: inherited method calling module-level import
d = lib.Derived()
r = d.baseMethod()
assert(r == true, "inherited method should use import")
<: "test 1 passed"

# Test 2: override — Derived's own baseMethod wins
o = lib.OverrideDerived()
r2 = o.baseMethod()
assert(r2 == true, "overridden method should use own version")
<: "test 2 passed"

# Test 3: multi-level inheritance
g = lib.GrandChild()
r3 = g.middleMethod()
assert(r3 == "middle", "multi-level inherited method should work")
<: "test 3 passed"

r4 = g.grandMethod()
assert(r4 == "grand", "own method on grandchild should work")
<: "test 4 passed"
