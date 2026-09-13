#!al
# Guard: break inside an anonymous function defined inside a loop body.
#
# Same corruption family as the named-nested-function form: the inner Jump
# keeps its placeholder offset while the outer loop patches an arbitrary
# instruction of the outer code. Today: "IndexError: constant pool index N
# out of bounds" at runtime before any call runs. Desired: a compile-time
# rejection reusing the existing "break outside loop" wording.
# See reviews/issues/ for the matching entry.

hits = 0
for x : [1, 2, 3] {
    g = function() {
        break
    }
    hits += 1
}
print("unreachable")
<: "unreachable"
