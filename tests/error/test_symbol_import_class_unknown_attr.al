#!al
# Named initializer with an unknown attribute on a symbol-imported class:
# the runtime kw-arg binding must reject it with a guiding error instead of
# silently dropping the argument.
import helper_box.Box
b = Box(wrong=1)
<: "unreachable"
