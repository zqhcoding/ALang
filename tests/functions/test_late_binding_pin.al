#!al
# Positive tests: loop-variable capture semantics (closures in a loop body
# capture that iteration's element binding -- per-iteration binding) and
# closed-upvalue liveness after the defining frame returns.

# 1. per-iteration capture: each closure sees its own iteration's value
fns = []
for i : range(3) {
    fns.append(function() {
        return i
    })
}
f0 = fns[0]
f1 = fns[1]
f2 = fns[2]
# range(3) materializes [0, 1, 2]; each iteration's binding freezes at the
# iteration boundary (per-iteration rule, module level included).
assert(f0() == 0 && f1() == 1 && f2() == 2,
       "loop-element captures are per-iteration: each sees its own value")

# 2. closures over the loop element keep their iteration's value after the loop
saved = []
for x : ["a", "b", "c"] {
    saved.append(function() {
        return x
    })
}
s0 = saved[0]
assert(s0() == "a", "closure created in the loop keeps its iteration's value")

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
