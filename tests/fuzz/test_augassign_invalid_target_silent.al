# RED guard (compiler): augmented assignment to an invalid target must be
# a compile error. Current behavior: the statement is silently dropped -
# the call target `f()` still executes (its side effect happens) while the
# load/binary-op result is discarded; a literal target (`1 += 2`) is also
# accepted. Desired: "invalid augmented-assignment target" compile error.
# Until fixed, this test FAILs because the process exits 0 with both
# side effects visible and no error.
function f() {
    print("f called")
    return 1
}
f() += 1
print("survived - must not print")
