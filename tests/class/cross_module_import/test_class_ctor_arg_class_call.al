# Bug repro: a class-construction call used as a positional constructor
# argument is misparsed as a named attribute binding when the constructed
# class lives in another module.
#
# Observed, at the trigger in this file:
#   class 'B' has no attribute named 'S'
#     b = B(7, 8, S(), "owner")
#
# The compiler treats the argument expression `S()` as the named-argument
# form `S = ()`, then fails the cross-module attribute check against the
# attribute name "S". The same construction inside B's own module
# (MakeB) works, and passing the instance through a local variable first
# also works -- only the inline class-construction argument form breaks.
#
# Expected: positional constructor arguments accept arbitrary expressions;
# the named-argument form requires an `=` (SPEC 6.2.1 named-argument
# syntax, class initializer binding). `S()` in argument position is a
# plain construction call, not a binding.

import class_ctor_arg_lib.B as B
import class_ctor_arg_lib as lib
import class_ctor_arg_style_lib.S as S

# Control 1: local-variable argument binds positionally.
s = S()
b1 = B(7, 8, s, "owner")
assert(b1.GetX() == 7, "local variable argument binds positionally")
assert(b1.GetS().v == 1, "style instance arrives through the variable")

# Control 2: same-module factory using the inline class call.
b2 = lib.MakeB(1, 2, "o")
assert(b2.GetS().v == 1, "same-module constructor accepts class-call argument")

# Trigger: inline class-construction call as a positional argument across
# the module boundary.
b3 = B(7, 8, S(), "owner")
assert(b3.GetX() == 7, "inline class-call argument binds positionally")
assert(b3.GetS().v == 1, "constructed argument instance is stored")

<: "All constructor-argument class-call cases passed\n"
