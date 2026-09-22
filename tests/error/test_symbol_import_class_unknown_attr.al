#!al
# Named initializer with an unknown attribute on a symbol-imported class:
# rejected at compile time with a guiding error (the imported-class
# initializer table knows the attribute set) instead of silently dropping
# the argument or failing late at runtime.
import helper_box.Box
b = Box(wrong=1)
<: "unreachable"
