# Bug repro: a cross-module inherited method executing under a JIT-traced
# caller frame resolves its module-global references through the caller
# module's global table instead of the defining module's.
#
# Observed, when Tick() is invoked on a subclass instance from inside a
# while loop (see test_class_inherit_jit_global_slot.al):
#   AttributeError: class 'P' has no method 'monotonic'
#     return time.monotonic() > 0
#            ^~~~~~~~~~~~~~~~~~~
#   The name `time` (slot 0 of this module's global table) resolved to the
#   test module's slot 0, which holds the imported class alias P.
# Expected: a method body compiled in module M keeps resolving its globals
# through M's global table regardless of the receiver's class or the
# caller frame (SPEC 12.1.10 module namespace rules; SPEC 7.9.1 inherited
# methods run the parent's body unchanged).

import time

class P {
    function Tick() {
        return time.monotonic() > 0
    }
}
