#!al
# JIT/interpreter equivalence for container operators in hot loops:
# list + list / list + scalar build fresh lists every iteration (GC churn
# through the recorded path), subscript load/store with in-range negative
# indexes, slicing, and ~list reversal. The aug-assign target is a local
# name; subscript aug-assign is a separate known defect (RED guard).

function ContainerLoop(iters) {
    acc = [1, 2]
    i = 0
    while i < iters {
        part = (acc + 3) + [4]
        part[0] = part[-1] + part[0]
        sl = part[0:2]
        part[1] = sl[0] + sl[1]
        rev = ~part
        acc = [rev[0] - rev[3], 2]
        i += 1
    }
    return acc
}

r = ContainerLoop(2000)
# The loop has period 2: [1,2] -> [-1,2] -> [1,2]. An even count lands on
# [1, 2]; every iteration allocates fresh lists (GC churn through the
# recorded path) and exercises negative in-range store, slicing, ~reverse.
assert(r.len == 2, "loop keeps a 2-element list, got len " + str(r.len))
assert(r[0] == 1 && r[1] == 2, "period-2 fixed point, got " + str(r))
r2 = ContainerLoop(2001)
assert(r2[0] == -1 && r2[1] == 2, "odd-iteration value, got " + str(r2))

# single-shot slices and tilde (both modes)
base = [0, 1, 2, 3, 4]
assert(base[1:4][1] == 2)
assert(base[::-1][0] == 4)
rv = ~base
assert(rv[0] == 4 && base[0] == 0)

<: "jit-equiv-container-ops OK"
