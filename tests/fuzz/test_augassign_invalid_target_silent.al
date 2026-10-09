# Guard (compiler): augmented assignment to an invalid target must be
# a compile error, never a silent drop. Before the fix the statement was
# accepted: the call target `f()` still executed (its side effect printed)
# while the load/binary-op result was discarded, and a literal target
# (`1 += 2`) exited 0 with no error at all. The verdict pins the compiler
# rejection ("invalid augmented-assignment target") and exit 1.
function f() {
    print("f called")
    return 1
}
f() += 1
print("survived - must not print")
