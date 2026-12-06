#!al
# Regression guard: module top-level `return` used to compile and then halt
# the module at runtime with no diagnostics (the non-fused path treated it
# as a stop). Compile time rejects it now.
return 5
<: "unreachable"
