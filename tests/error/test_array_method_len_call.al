#!al
# Regression guard: `.len()` method-call form is not SPEC syntax (SPEC defines
# `.len` as a property). It must fail with a clear error, not silently misbehave.
#
# Issue #4: HandleArrayMethod reported "unknown array method 'len'" which is
# misleading — `.len` property exists. Fixed to hint the correct property form:
#   error: 'len' is a property, not a method -- use '.len' without parentheses
# Guard keeps the error (exit != 0).

result = [1, 2, 3]
<: result.len()