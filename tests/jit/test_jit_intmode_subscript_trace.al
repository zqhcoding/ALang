#!al
# Guard: pure-int list (intMode) subscript loads trace and compile.
# A pure-int list stores its elements in intElements with the generic vector
# empty; the recorder used to bail on the elements-based bounds check, so the
# hot loop stayed interpreted forever. The dedicated int-mode load reads the
# int storage directly; the compiled sequence re-checks the listData shape,
# the intMode byte and the bounds at runtime and side-exits on any mismatch.
# Phase B and C replay each compiled loop after the list changed underneath
# (flush to mixed mode, reassignment to another pure-int list) - the replay
# must stay correct in both the guard-fired and re-recorded outcomes.

function PhaseA() {
    arr = [10, 20, 30, 40]
    i = 0 : int
    rsum = 0 : int
    while i < 3000 {
        rsum = rsum + arr[i % 4]
        i = i + 1
    }
    return rsum
}

function PhaseB() {
    arr2 = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    i2 = 0 : int
    s2 = 0 : int
    while i2 < 1500 {
        s2 = s2 + arr2[i2 % 10]
        i2 = i2 + 1
    }
    if s2 != 8250 {
        return false
    }
    arr2.append(0.5)
    if arr2.len != 11 || arr2[10] != 0.5 || arr2[0] != 1 {
        return false
    }
    i2 = 0 : int
    s2b = 0 : int
    while i2 < 1500 {
        s2b = s2b + arr2[i2 % 10]
        i2 = i2 + 1
    }
    return s2b == 8250
}

function PhaseC() {
    arr3 = [5, 6, 7, 8]
    i3 = 0 : int
    s3 = 0 : int
    while i3 < 1000 {
        s3 = s3 + arr3[i3 % 4]
        i3 = i3 + 1
    }
    if s3 != 6500 {
        return false
    }
    arr3 = [7, 7, 7, 7]
    i3 = 0 : int
    s3b = 0 : int
    while i3 < 1000 {
        s3b = s3b + arr3[i3 % 4]
        i3 = i3 + 1
    }
    return s3b == 7000
}

assert(PhaseA() == 75000, "phase A sum, want 75000")
assert(PhaseB(), "phase B flush replay stays correct")
assert(PhaseC(), "phase C reassignment replay stays correct")

# Interpreter-equivalence edges (cold shapes, never traced).
arr4 = [10, 20, 30]
assert(arr4[-1] == 30, "negative index reads the tail")
assert(arr4[1] == 20, "plain index reads the middle")
threw = false
try {
    arr4[3]
} catch e : IndexError {
    threw = true
}
assert(threw, "out-of-bounds on a pure-int list throws IndexError")

<: "PASS: jit int-mode subscript trace and replay stay correct"
