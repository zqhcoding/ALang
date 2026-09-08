#!al
# SPEC §16.1.6: `<:` / `>:` are independent compound operators, NOT a paired bracket
# (`<>` is not used as a pairing symbol anywhere; `print()` equals `<:`)
# Note: `>:input`/`input()` EOF semantics are covered by
# 18_other/6_builtin_functions/test_input_spec.al.

x = 5
<: "angle-io: output operator works"
<: x

# `<:` does not modify the operand
assert(x == 5)

# print() is equivalent to `<:`
print("angle-io: print equivalent")

<: "PASS: §16.1.6 angle operators"
