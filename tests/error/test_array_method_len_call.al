#!al
# Regression guard: `.len()` method-call form is not SPEC syntax (SPEC defines
# `.len` as a property). It must fail with a clear error, not silently misbehave.
#
# Issue #4: HandleArrayMethod reports "unknown array method 'len'" which is
# misleading — `.len` property exists. Ideally the message should hint the
# correct property form. Guard keeps the error (exit != 0).

result = [1, 2, 3]
<: result.len()