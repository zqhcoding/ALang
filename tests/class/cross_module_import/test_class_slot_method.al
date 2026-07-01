# Test: calling method on class slot (ClassName.method()) cross-module
# Ensures import bindings inside methods are resolved correctly

import class_slot_method_lib as lib

# Test 1: Method on class slot directly
r = lib.C.F()
assert(r == true, "C.F() on class slot should resolve fs.exists('/')")

# Test 2: Multiple method calls on class slot
r2 = lib.C.G()
assert(r2 == false, "C.G() on class slot should return false")

# Test 3: Instance creation still works alongside class slot calls
c = lib.C()
r3 = c.F()
assert(r3 == true, "Instance method should still work alongside class slot calls")

<: "All class slot method tests passed"
