#!al
# Guard: a module-level for-in whose element name collides with an intrinsic
# (e.g. `id` from the builtin function list) shadows the builtin from the loop
# onward, matching the module-level assignment/import shadowing rule:
#   - in-loop reads of the element name resolve to the iterated element,
#   - the binding keeps the last iterated value after the loop,
#   - a later module-level assignment of the same name rebinds the same slot,
#   - the iterator expression is a pre-loop snapshot: a self-referencing
#     iterator (e.g. `for sorted : sorted(xs)`) still calls the builtin.
# Covers the generic path, the range(N) specialized lowering, reversed
# iteration, nested and consecutive loops, closures, in-loop element writes,
# and the function-scope contrast (function loops stay function-local).
#
# Per-file name budget: each module-level shadow is permanent for the rest of
# this module, so every scenario uses a distinct intrinsic name and no later
# code calls that intrinsic bare.

# ---- Generic list loop, simple-name iterator: in-loop reads + collection ----
items = ["open", "save"]
values = []
for id : items {
    values.append(id)
}
assert(values.len == 2, %"loop must visit every element, got {values.len}")
assert(values[0] == "open", "loop binding must shadow the intrinsic")
assert(values[1] == "save", "each iteration must update the binding")
assert(id == "save", "element binding keeps the last iterated value")

# Assignment consistency: the loop binding behaves like a module variable.
id = "rebound"
assert(id == "rebound", "module assignment rebinds the loop element name")

# ---- Pre-loop descriptor read, then a loop over the same name ----
hexDesc = hex
assert(type(hexDesc).name == "intrinsic", "bare intrinsic read before the loop binds the descriptor")
hexSeen = []
for hex : [255, 256] {
    hexSeen.append(hex)
}
assert(hexSeen[0] == 255 && hexSeen[1] == 256, "loop over an intrinsic name read earlier still binds elements")
assert(hex == 256, "loop binding takes over from the pre-loop descriptor read")
assert(type(hexDesc).name == "intrinsic", "value captured before the loop stays the descriptor")

# ---- range(N) specialized lowering with break + assignment rebind ----
minHits = []
for min : range(10) {
    minHits.append(min)
    if min >= 2 {
        break
    }
}
assert(minHits.len == 3 && minHits[2] == 2, "range loop binds intrinsic-named element")
assert(min == 2, "post-loop value after break is the last iterated element")
min = 42
assert(min == 42, "assignment rebinds like a module-level assignment shadow")

# ---- Reversed iteration ----
maxSeen = []
for max : ~["r1", "r2"] {
    maxSeen.append(max)
}
assert(maxSeen[0] == "r2" && maxSeen[1] == "r1", "reversed loop binds intrinsic-named element")
assert(max == "r1", "reversed loop keeps the last iterated value")

# ---- Self-referencing iterator: the pre-loop snapshot calls the builtin ----
sortedSeen = []
for sorted : sorted([3, 1, 2]) {
    sortedSeen.append(sorted)
}
assert(sortedSeen.len == 3, %"iterator snapshot must visit all elements, got {sortedSeen.len}")
assert(sortedSeen[0] == 1 && sortedSeen[1] == 2 && sortedSeen[2] == 3, "iterator resolves to the builtin before the first element store")
assert(sorted == 3, "element binding keeps the last iterated value")

# ---- Nested loops reusing the same intrinsic element name ----
nestedSeen = []
for ord : ["o1", "o2"] {
    nestedSeen.append(ord)
    for ord : ["i1", "i2"] {
        nestedSeen.append(ord)
    }
}
assert(nestedSeen.len == 6, "nested loops visit all combinations")
assert(nestedSeen[0] == "o1" && nestedSeen[1] == "i1" && nestedSeen[2] == "i2", "inner loop shadows within itself")
assert(nestedSeen[3] == "o2", "outer iteration re-stores its element after the inner loop")
assert(ord == "i2", "innermost binding keeps its last value")

# ---- Consecutive loops with break in between ----
chrHits = 0
for chr : ["m1", "m2"] {
    chrHits = chrHits + 1
    break
}
assert(chrHits == 1, "break leaves the first loop after one iteration")
assert(chr == "m1", "post-break value is the iterated element")
for chr : ["n1", "n2"] {
    chrHits = chrHits + 10
}
assert(chrHits == 21, "second loop runs completely")
assert(chr == "n2", "second loop rebinds the same element name")

# ---- Closure defined inside the loop reads the element binding ----
savedClo = void
for abs : ["c1", "c2", "c3"] {
    function GetAbs() {
        return abs
    }
    savedClo = GetAbs
}
assert(savedClo() == "c3", "closure reads the module element binding, not the intrinsic")

# ---- In-loop element write: next iteration re-stores, post-loop keeps the write ----
writeSeen = []
for bin : ["w1", "w2"] {
    writeSeen.append(bin)
    bin = "overwritten"
    writeSeen.append(bin)
}
assert(writeSeen[0] == "w1" && writeSeen[1] == "overwritten", "in-loop write is visible in the same iteration")
assert(writeSeen[2] == "w2" && writeSeen[3] == "overwritten", "next iteration re-stores the iterated element")
assert(bin == "overwritten", "post-loop value is the last body write")

# ---- Iterator expression evaluated exactly once ----
iterCalls = []
function MakeOnce() {
    extern iterCalls
    iterCalls.append(1)
    return ["a", "b"]
}
onceSeen = []
for next : MakeOnce() {
    onceSeen.append(next)
}
assert(iterCalls.len == 1, "iterator expression evaluated exactly once for intrinsic-named element")
assert(onceSeen[0] == "a" && onceSeen[1] == "b", "call-iterator loop binds intrinsic-named element")
assert(next == "b", "call-iterator loop keeps the last value")

# ---- Function-scope contrast: loops there shadow locally only ----
function LenLoopLocal() {
    seen = []
    for len : ["x", "yy"] {
        seen.append(len)
    }
    return seen
}
lenLocal = LenLoopLocal()
assert(lenLocal[0] == "x" && lenLocal[1] == "yy", "function-scope loop shadows the intrinsic locally")
assert(len(lenLocal) == 2, "module len() stays callable after a function-scope loop")

function StrLoopLocal() {
    parts = []
    for str : ["a", "b"] {
        parts.append(str)
    }
    return parts
}
strLocal = StrLoopLocal()
assert(strLocal[0] == "a" && strLocal[1] == "b", "function-scope type-descriptor element shadows locally")
assert(str(7) == "7", "module str() stays callable after a function-scope loop")

<: "test_for_intrinsic_name_binding: PASS"
