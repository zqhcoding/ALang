#!al
# Positive pins: loop-variable capture semantics (SPEC 5.2.2: closures in a
# loop body capture the element slot -- late binding; all closures observe
# the final value) and closed-upvalue liveness after the defining frame
# returns.

# 1. late binding: every closure sees the final element value
fns = []
for i : range(3) {
    fns.append(function() {
        return i
    })
}
f0 = fns[0]
f1 = fns[1]
f2 = fns[2]
# range(3) materializes [0, 1, 2] (SPEC 5.2.3); the shared element slot keeps
# the last-iterated value 2 after the loop (SPEC 5.2.2 last-value rule).
assert(f0() == 2 && f1() == 2 && f2() == 2,
       "loop-element captures are late-binding: all see the final value")

# 2. closures over the loop element after the loop ends
saved = []
for x : ["a", "b", "c"] {
    saved.append(function() {
        return x
    })
}
s0 = saved[0]
assert(s0() == "c", "closure created in the loop reads the slot after the loop")

# 3. closed upvalue survives the parent frame and stays shared (write path)
function MakePair() {
    n = 0
    function Set(v) {
        extern n
        n = v
        return n
    }
    function Get() {
        return n
    }
    return [Set, Get]
}
pair = MakePair()
setter = pair[0]
getter = pair[1]
setter(41)
assert(getter() == 41, "extern write through the closed upvalue is visible to the sibling")
setter(42)
assert(getter() == 42, "second extern write updates the shared cell")

# 4. deep chain: 3-level nesting captures the outermost local
function L1() {
    base = 100
    function L2() {
        function L3() {
            return base
        }
        return L3
    }
    return L2()
}
l3 = L1()
assert(l3() == 100, "transitive upvalue capture across 3 levels")

<: "PASS: late binding and closed upvalues"
