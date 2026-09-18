#!al
# RED guard: `not` must implement the same truthiness as conditions.
# Conditions accept strings (empty falsy, non-empty truthy, pinned by
# tests/control_flow/test_condition_truthiness.al), but the not/! operator
# rejects strings entirely with a TypeError. `not x` and
# "if x {} else {}" must agree for every type conditions accept.

assert(not "" == true, "not '' must be true (empty string is falsy)")
assert(not "a" == false, "not 'a' must be false")
assert(not "0" == false, "not '0' must be false (non-empty string is truthy)")

# bool/int/float agreement (already supported).
assert(not true == false)
assert(not 0 == true)
assert(not 0.0 == true)
assert(not 1 == false)

# Container truthiness unification is an open design question
# (bool() says empty container is falsy, conditions reject containers);
# not covered by this guard.

<: "not-truthiness OK"
