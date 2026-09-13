#!al
# Guard: break inside a function that is itself defined inside a loop body.
#
# The loop bookkeeping (pendingBreakJumps_/pendingContinueJumps_) lives on the
# Compiler object and is not saved/reset when a nested or anonymous function
# opens a new code object, so the loop-exit patch writes its target offset into
# an arbitrary instruction of the OUTER code while the inner Jump keeps its
# placeholder offset. Observable today: runtime "IndexError: constant pool
# index N out of bounds" reported at a bogus position, before any call runs.
# Desired: a compile-time rejection (break outside loop) for both forms.
# See reviews/issues/ for the matching entry.

i = 0
while (i < 3) {
    i += 1
    function f() {
        break
    }
}
print("unreachable")
<: "unreachable"
