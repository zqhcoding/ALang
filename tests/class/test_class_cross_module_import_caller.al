# Bug reproduction caller: cross-module import of class method
# that uses imported module functions inside the method body.
#
# This test imports test_class_cross_module_import and calls
# GetHome(), which internally calls _inst.Run() where Run()
# uses os.getEnv("HOME"). The bug causes `os` to resolve as
# the class instance instead of the imported module, producing:
# "class '...cross_module_import' has no method 'getEnv'"
#
# Expected: GetHome() returns the HOME environment variable path.
# Actual: runtime error — imported module name resolves as class instance.

import test_class_cross_module_import

h = test_class_cross_module_import.GetHome()
assert(h != void, "cross-module class method should access imported module")
assert(h.len > 0, "cross-module class method should return HOME path")
<: "cross-module class method import access test passed"
