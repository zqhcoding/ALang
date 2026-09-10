#!al
# Regression guard: unknown type names are silent no-ops.
# `x : foo = 1` compiles and runs (exit 0): CompileTypeDecl maps unknown
# names to varType=End (no runtime check), matches() passes unknown base
# types, and GetSlotTypeFromName returns SlotInvalid (return path skips).
#
# Desired: compile error — the annotation name is not in the supported list
# (int, float, bool, str, string, bytes, list, set, dict, tensor, void).
x : foo = 1
<: "unreachable"
