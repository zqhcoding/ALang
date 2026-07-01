# Bug reproduction: cross-module class instantiation fails.
#
# In A-Lang, defining and instantiating a class in the same module works:
#   class Foo { ... }
#   obj = Foo()           # OK
#
# But importing and instantiating from another module fails:
#   import path/defmod
#   obj = defmod.Box()    # FAILS: "class 'defmod' has no method 'Box'"
#   obj = Box()           # also fails with symbol import
#
# The workaround is to provide a factory function in the defining module
# (NewBox() in defmod.al works via cross-module function call).
# But native ClassName() syntax should work regardless of module boundary.

import defmod

# Test 1: direct instantiation via module (should work, currently fails)
b1 = defmod.Box()
b1.Set(42)
assert(b1.Get() == 42, "direct module instantiation should work")

# Test 2: symbol import + direct call (should work, currently fails)
import defmod.Box
b2 = Box()
b2.Set(99)
assert(b2.Get() == 99, "symbol import instantiation should work")

# Test 3: workaround via factory function (should work already)
b3 = defmod.NewBox()
b3.Set(7)
assert(b3.Get() == 7, "factory function workaround should work")

<: "All cross-module class instantiation tests passed\n"
