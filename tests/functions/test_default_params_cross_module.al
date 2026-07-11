#!al
# Test: default param values work when function is called from an imported module
# Bug: the VM throws "variable 'X' used before initialization" when a default-valued
# parameter is used inside the function body, if the function is in an imported module.
# Expected: calling Foo(1) should use default b=0 and return 0.

import test_default_params_cross_module_helper

r = test_default_params_cross_module_helper.Foo(1)
assert(r == 0)

r2 = test_default_params_cross_module_helper.Foo(5, 3)
assert(r2 == 3)

r3 = test_default_params_cross_module_helper.Greet()
assert(r3 == "Hello, World!")

r4 = test_default_params_cross_module_helper.Greet("Alice")
assert(r4 == "Hello, Alice!")

<: "All cross-module default param tests passed\n"
