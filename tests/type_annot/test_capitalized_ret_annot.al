#!al
# Regression guard: capitalized type spellings must be
# rejected on the RETURN path too. `function f() : Float { ... }` is
# currently ENFORCED via GetSlotTypeFromName's case-variant aliases
# ("Float" -> SlotFloat) — accepted behavior that contradicts the
# variable-annotation path where "Float" is a silent no-op.
#
# Desired: compile error "'Float' is incorrect, use 'float'".
function f() : Float {
  return 1.0
}

f()
<: "unreachable"
