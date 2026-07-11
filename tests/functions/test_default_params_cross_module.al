#!al
# Extended test: cross-module default param values for all literal types
# and multiple defaults, required+default mixing.

import test_default_params_cross_module_helper

# int default (already tested, keep for completeness)
assert(test_default_params_cross_module_helper.Foo(1) == 0)
assert(test_default_params_cross_module_helper.Foo(5, 3) == 3)

# string default
assert(test_default_params_cross_module_helper.Greet() == "Hello, World!")
assert(test_default_params_cross_module_helper.Greet("Alice") == "Hello, Alice!")

# float default
assert(test_default_params_cross_module_helper.WithFloat(10) == 10.5)
assert(test_default_params_cross_module_helper.WithFloat(10, 3.7) == 13.7)

# bool default
assert(test_default_params_cross_module_helper.WithBool() == false)
assert(test_default_params_cross_module_helper.WithBool(true) == true)

# multiple defaults
assert(test_default_params_cross_module_helper.MultiDefaults() == 10)
assert(test_default_params_cross_module_helper.MultiDefaults(10) == 19)
assert(test_default_params_cross_module_helper.MultiDefaults(10, 20) == 37)

# required + default
assert(test_default_params_cross_module_helper.RequiredDefault(1) == 31)
assert(test_default_params_cross_module_helper.RequiredDefault(1, 2) == 23)
assert(test_default_params_cross_module_helper.RequiredDefault(1, 2, 3) == 6)

<: "All extended cross-module default param tests passed\n"
