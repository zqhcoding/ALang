# Bug repro: a subclass instance running an inherited method loses the
# parent module's namespace for module-qualified function calls inside that
# method body.
#
# Observed, on the subclass instance call (see test_class_inherit_module_fn_call.al):
#   AttributeError: class '<repo>/tests/class/cross_module_import/P' has no
#   method 'getEnv'
#     return os.getEnv("PATH", "none") != "none"
#            ^~~~~~~~~~~~~~~~~~~~~~~~~
#   Parent instances execute the very same method fine, before and after the
#   subclass definition. Only the subclass instance path fails, so the
#   compile-time binding of `os.getEnv` resolves against the runtime class
#   of the receiver instead of the module that defines the method.
#
# Expected: a method body compiled in module M keeps resolving
# `module.function` calls through M's imports regardless of whether the
# receiver is M's class or a subclass defined elsewhere (SPEC 12.1.10
# module namespace rules; SPEC 7.9.1 inherited methods run the parent's
# body unchanged).

import os

class P {
    function F() {
        # PATH exists on every platform (HOME is not set in plain Windows
        # sessions); the var itself is irrelevant - this call only exercises
        # module-qualified resolution from an inherited method body.
        return os.getEnv("PATH", "none") != "none"
    }
}
