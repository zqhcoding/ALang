#!al
# Shift counts outside [0, 63] are a RuntimeError (no silent truncation and
# no C++ UB). This file triggers the << case; the >> case raises the same
# error shape ("shift count out of range for >>"). The count here is a
# heap-boxed int64 (2^62), far beyond the inline Int47 range.

big = 1 << 62
<: "unreachable"
x = 1 << big
<: "also unreachable"
