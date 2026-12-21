# Chained coroutine waits must not exhaust the native stack.
#
# RunCoroUntilDone's assist branch runs a queued/suspended target's slices
# locally (nested pump). When the target's slice itself waits on ITS child,
# HandleCoroMethod opens another nested pump: each chain level costs several
# large native frames (RunCoroSlice + assist loop + dispatch) with no depth
# accounting. At chain depth ~91 (default 8MB thread stack) the stack guard
# page is hit: silent SIGBUS/SIGLL with NO diagnostics - the abort-forensics
# dump writer itself faults on the exhausted stack (ResolveDumpDir ->
# __vfprintf), so stderr stays empty.
#
# The parked-chain guard (resultPinFor hops >= 128, "wait chain too deep")
# never trips for this recursion: local slicing does not park, so no pins
# accumulate. All runtime modes are affected; only the depth threshold
# differs (default parallel ~91, single-worker / non-M:N ~2000).
#
# Contract pinned here: a deep wait chain either completes or raises a
# catchable error with stack-safe headroom - it must never die on the guard
# page.

func Leaf() {
    return 1
}

# The deepest failed wait leaves its already-spawned child behind. When the
# single-worker form's exit drain runs that child, it would continue the
# chain and hit the same budget a second time, after main returned, where
# the fault has no observer. The catch block raises this flag so the
# leftover ends at its first slice instead.
aborted = false

func Chain(depth) {
    if aborted {
        return 0
    }
    if depth <= 0 {
        l = co Leaf()
        return l.wait(2000)
    }
    s = co Chain(depth - 1)
    return s.wait(5000)
}

# Shallow chains complete normally.
assert(Chain(50) == 1)

# Deep chain: completion or a catchable error are both acceptable; a native
# stack overflow (silent SIGBUS/SIGILL) is the defect being guarded.
deepOk = false
deepErr = false
try {
    if Chain(5000) == 1 {
        deepOk = true
    }
} catch e {
    deepErr = true
    aborted = true
}
assert(deepOk || deepErr)
print("PASS")
