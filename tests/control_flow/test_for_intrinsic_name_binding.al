# A module-level loop reads the intrinsic instead of the iteration value.
# Run: AL_MEM_DEBUG=0 timeout 120 "$AL_BIN" tests/control_flow/test_for_intrinsic_name_binding.al
# Observed: AssertionError: loop binding must shadow the intrinsic.
# Expected: both assertions pass and the process exits zero.
values = []
for id : ["open", "save"] {
    values.append(id)
}
assert(values[0] == "open", "loop binding must shadow the intrinsic")
assert(values[1] == "save", "each iteration must update the binding")
