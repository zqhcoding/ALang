#!al
# Negative test: postfix type annotation in call arguments is rejected.
# A-Lang does not support foo(5 : int) syntax.
# Users should use type conversion builtins: foo(int(x)), foo(float(x)).
#
# Each case below must produce a compile error.

import time

function Double(v) { return v * 2 }

class Box {
    method Scale(v) { return v * 3 }
}

# Case 1: annotation on native module function argument
r1 = time.strftime("%Y-%m-%d", 1786929822.0 : float)

# Case 2: annotation on user function argument
r2 = Double(21 : int)

# Case 3: annotation on class method argument
b = Box()
r3 = b.Scale(7 : int)
