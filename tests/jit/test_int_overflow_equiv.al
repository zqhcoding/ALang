#!al
# JIT: int arithmetic across the Int47 inline boundary and toward INT64
# extremes must behave IDENTICALLY with JIT on and off. ALang ints are
# int64: [-2^47, 2^47-1] is stored inline in the NaN-boxed Slot; wider
# values are heap-boxed (kTagInt64Box) by the VM, and the JIT side-exits
# to the interpreter on Int47 overflow or boxed values (no truncation).
#
# The loop grows a value past 2^46 via repeated doubling, so the inline
# boundary is crossed mid-loop; JIT and interpreter must agree on every
# step and produce the exact 2^60 (no 48-bit truncation, no float decay).
# Wrap semantics at the int64 extremes are covered by
# tests/basic/test_int64_boxing_boundary.al.

v = 1 : int
i = 0 : int
while i < 60 {
    v = v * 2
    i = i + 1
}
# 60 doublings == 2^60, exact through the heap-boxed representation
assert(v == 1152921504606846976)
<: v
