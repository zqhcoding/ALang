# Bug repro driver for class_inherit_jit_global_slot_lib.al: a subclass
# instance executing an inherited method from inside a loop (JIT-traced
# caller frame) must keep resolving that method's globals through the
# defining module's global table.
#
# Observed: the first loop iteration aborts with
#   AttributeError: class 'P' has no method 'monotonic'
# Controls (parent instances, interpreted top-level calls) pass.

import class_inherit_jit_global_slot_lib.P as P

# Control 1: parent instance, interpreted top-level call site.
assert(P().Tick(), "parent instance resolves time through its own module")

# Trigger: subclass of the imported parent defined in this module.
class C(P) {}

# Control 2: parent instance still fine before the loop.
assert(P().Tick(), "parent instance fine before loop")

c = C()
i = 0
while i < 8 {
    # Trigger: inherited method called from a JIT-traced loop frame.
    assert(c.Tick(), "subclass instance keeps parent module globals in loop")
    assert(P().Tick(), "parent instance keeps parent module globals in loop")
    i += 1
}

<: "All cross-module inherited-method JIT global-slot cases passed\n"
