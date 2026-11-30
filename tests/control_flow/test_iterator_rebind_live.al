#!al
# Positive pins: for-in iterator binding semantics.
# - a call expression iterator is evaluated exactly once (snapshot object;
#   detailed side-effect coverage lives in test_for_iter_eval_once.al)
# - a plain Name iterator is re-loaded at every loop head (live view for the
#   object): rebinding the name to a SHORTER list inside the body truncates
#   the loop because the hidden index is checked against the new length
# - the visit COUNT is the loop-entry snapshot: rebinding to a longer list
#   does not extend the loop (a self-extending rebind chain would walk
#   unboundedly otherwise)

function Src() {
    return [1, 2, 3]
}

total = 0
for v : Src() {
    total += v
}
assert(total == 6, "call-iterator snapshot iterates the original list, got " + str(total))

arr = [1, 2, 3]
t2 = 0
for v : arr {
    t2 += v
    arr = [100]
}
assert(t2 == 1, "Name-iterator rebind is a live view: after iter1 the name is [100] and hidden idx=1 >= len 1 ends the loop, got " + str(t2))

arr2 = [1]
t3 = 0
guard = 0
for v : arr2 {
    t3 += v
    guard += 1
    assert(guard <= 10, "runaway loop on rebind-extend (visited " + str(guard) + " elements)")
    arr2 = [1, 10, 100]
}
assert(guard == 1, "the visit count is the loop-entry snapshot: rebind-extend adds no visits, got " + str(guard))
assert(t3 == 1, "rebind-extend accumulates only the original elements, got " + str(t3))

<: "PASS: iterator rebind live view"
