#!al
# Guard: a call whose argument list is never closed must be a compile error.
# Today the parser silently terminates the call at end of line when it
# expects ',' or ')' inside the argument list:
#   - statement position: the callee is compiled as a bare name expression
#     and immediately discarded (LoadIntrin + PopTop) - the call, its
#     arguments and ALL side effects vanish with zero diagnostics;
#   - assignment position: the bare callee itself (an intrinsic / function
#     object) is assigned to the target;
#   - a trailing // or # comment that swallows the closing bracket is the
#     most natural way to write this typo (Python habit), but the defect
#     is independent of comments - a plain missing ')' behaves the same.
# List/dict literals with the same typo already fail loudly; only the call
# form is silently miscompiled.
print("first"
print("second")
x = abs(-5
<: "unreachable"
