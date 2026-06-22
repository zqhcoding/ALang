# Bug reproduction: imported module name inside class method resolves
# as class instance when called via cross-module import wrapper.
#
# Expected: clsimport.GetHome() returns HOME environment variable.
# Actual: runtime error "class 'classmod' has no method 'getEnv'"
# because `os` inside MyClass.Run() is resolved as the class instance
# (this) instead of the imported os module.
#
# Root cause: A-Lang compiler/VM name resolution bug — when a class
# method is invoked through a cross-module import chain (extern _inst;
# _inst.Run()), the imported module symbols inside the method body
# (e.g., `os`) incorrectly resolve to the class instance scope instead
# of the module's global scope.
#
# The same code works correctly when called inline within the defining
# module (see classmod.al: _inst.Run() works fine).

import classmod

h = classmod.GetHome()
assert(h != void, "cross-module class method should access imported module os")
assert(h.len > 0, "should return HOME path")
<: "cross-module class method import test passed"
