#!al
# Slice assignment is not supported; the compiler must reject it
# with a proper source diagnostic (file:line:col + caret), not the internal
# error log that carries no source location.
lst = [1, 2, 3, 4]
lst[1:3] = [9, 9]
<: lst
