# Bug reproduction: imported module name resolves as class instance
# when a class method is called via cross-module import wrapper.
#
# Inside MyClass.Run(), `os.getEnv("HOME")` should resolve `os` as
# the imported module (priority: global/scope chain). But when the
# method is invoked through a cross-module wrapper function
# (extern _inst; _inst.Run()), `os` incorrectly resolves to
# the class instance (`this`), producing error:
# "class 'clsmod' has no method 'getEnv'"
#
# The same code works correctly when called inline within the
# defining module. The bug only manifests via cross-module import.

import os

class MyClass {
    val = 0
    method Run() {
        # os should resolve to the imported module, not the class instance
        home = os.getEnv("HOME")
        return home
    }
}

_inst = MyClass()

# Inline call — this works correctly
inlineResult = _inst.Run()
assert(inlineResult != void, "inline call should work")
assert(inlineResult.len > 0, "inline call should return HOME path")

function GetHome() {
    extern _inst
    return _inst.Run()
}

# Same-module wrapper call — should also work
wrapperResult = GetHome()
assert(wrapperResult != void, "wrapper call should work")
assert(wrapperResult.len > 0, "wrapper call should return HOME path")

# Cross-module import — this is where the bug manifests.
# To test: create a separate test file that imports this module
# and calls GetHome(). See test_class_cross_module_import_caller.al.

<: "same-module class method import access tests passed (cross-module needs separate test)"
