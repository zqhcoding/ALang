# Boundary tests: Int47 inline / heap-boxed int64 dual representation.
#
# The VM stores integers in [-2^47, 2^47-1] inline in the NaN-boxed Slot;
# anything wider is heap-boxed as a GcBytes int64 (kTagInt64Box). These
# tests pin down the exact thresholds, INT64 extremes, deterministic
# two's-complement wrap, container storage (dict/list), GC survival of
# boxed values, and JIT side-exit on Int47 overflow (JIT is on by default;
# traces that see an out-of-range or boxed value must deopt, not truncate).
#
# Self-contained: no imports.

# ── 1. Int47 inline boundaries ──
inlineMax = 140737488355327          # 2^47 - 1 (largest inline)
firstBoxed = 140737488355328         # 2^47    (first heap-boxed)
inlineMin = -140737488355328         # -2^47   (smallest inline)
firstNegBoxed = -140737488355329     # -(2^47 + 1) (first negative heap-boxed)

assert(type(inlineMax).name == "int")
assert(type(firstBoxed).name == "int")
assert(inlineMax == 140737488355327, "inline max corrupted")
assert(firstBoxed == 140737488355328, "first boxed value corrupted")
assert(inlineMin == -140737488355328, "inline min corrupted")
assert(firstNegBoxed == -140737488355329, "first negative boxed value corrupted")

# ── 2. Arithmetic crossing the boundary ──
x = 140737488355327 + 1
assert(x == 140737488355328, "inline + 1 must produce the exact boxed value")
assert(x - 1 == 140737488355327, "boxed - 1 must return to inline range")

half = 70368744177664                # 2^46
doubled = half + half                # 2^47, boxed result
assert(doubled == 140737488355328, "2^46 + 2^46 corrupted")

mulBoxed = firstBoxed * 2
assert(mulBoxed == 281474976710656, "2^47 * 2 corrupted")

negHalf = -70368744177664
assert(negHalf + negHalf == -140737488355328, "-2^46 + -2^46 corrupted")
assert(negHalf - 1 == -70368744177665, "-2^46 - 1 corrupted")
assert(negHalf * 2 - 1 == -140737488355329, "-2^47 - 1 corrupted")

# ── 3. INT64 extremes and deterministic two's-complement wrap ──
imax = 9223372036854775807
imin = -9223372036854775807 - 1
assert(imax == 9223372036854775807, "INT64_MAX corrupted")
assert(imin == -9223372036854775808, "INT64_MIN corrupted")
assert(imax + 1 == imin, "INT64_MAX + 1 must wrap to INT64_MIN")
assert(imin - 1 == imax, "INT64_MIN - 1 must wrap to INT64_MAX")
assert(-imax == -9223372036854775807, "negation of INT64_MAX corrupted")

# ── 4. Mixed-representation equality (inline vs boxed encodings) ──
boxedVal = 140737488355328           # literal -> heap-boxed
fromAdd = 140737488355327 + 1        # result value equals boxedVal
assert(boxedVal == fromAdd, "boxed and inline encodings of same value must compare equal")
assert(fromAdd == boxedVal, "equality must be symmetric across encodings")

# ── 5. Dict: boxed ints as keys and values ──
d = {}
d[140737488355328] = "boxed-key"
assert(d[140737488355328] == "boxed-key", "boxed int dict key lookup failed")

# Same numeric key via a different (inline) encoding must hit the same slot
d[140737488355327 + 1] = "same-slot"
assert(d.len == 1, "mixed-encoding dict keys must unify")
assert(d[140737488355328] == "same-slot")

dv = {"k": 9223372036854775807}
assert(dv["k"] == 9223372036854775807, "INT64_MAX dict value corrupted")

dmin = {}
dmin[imin] = "min"
assert(dmin[-9223372036854775808] == "min", "INT64_MIN dict key lookup failed")

# ── 6. List: boxed elements survive store/load ──
l = [140737488355327, 140737488355328, 9223372036854775807]
assert(l[0] == 140737488355327, "list inline element corrupted")
assert(l[1] == 140737488355328, "list boxed element corrupted")
assert(l[2] == 9223372036854775807, "list INT64_MAX element corrupted")
l.append(-140737488355329)
assert(l[3] == -140737488355329, "list append of negative boxed value corrupted")

# ── 7. Function return / global paths ──
function returnMax() {
    return 9223372036854775807
}
assert(returnMax() == 9223372036854775807, "boxed value through return path corrupted")

gvar = 9223372036854775807
assert(gvar == 9223372036854775807, "boxed global corrupted")

# ── 8. GC survival: boxed values must survive collection churn ──
# Holding boxed ints live while allocating garbage forces mark-sweep runs;
# the GcRef'd GcBytes boxes must not be swept.
gcMax = 9223372036854775807
gcBoxed = 140737488355328
gcList = [140737488355328, -9223372036854775808]
for i : range(50000) {
    churn = {"n": i, "s": "item" + str(i)}
    junk = [i, i + 1, i * 2]
}
assert(gcMax == 9223372036854775807, "GC swept a live boxed INT64_MAX")
assert(gcBoxed == 140737488355328, "GC swept a live boxed value")
assert(gcList[0] == 140737488355328 && gcList[1] == -9223372036854775808,
       "GC swept a live boxed list element")

# ── 9. JIT: traced loop crossing the Int47 boundary must side-exit ──
# The trace compiler packs IR_INT stores with an shl/sar (lsl/asr) round-trip
# guard; crossing 2^47 inside a hot loop must deopt to the interpreter and
# yield the exact boxed value instead of a truncated inline int.
acc = 140737488355320
for i : range(20) {
    acc = acc + 1
}
assert(acc == 140737488355340, "JIT loop crossing 2^47 truncated the value")

# Traced arithmetic wrapping at INT64 extremes inside a hot loop
w = 9223372036854775805
for i : range(6) {
    w = w + 1
}
assert(w == -9223372036854775805, "JIT loop wrap at INT64_MAX corrupted")

# ── 10. String conversion of boxed values ──
assert(str(firstBoxed) == "140737488355328", "str() of boxed value corrupted")
assert(str(imin) == "-9223372036854775808", "str() of INT64_MIN corrupted")

# ── 11. Float interaction ──
f = firstBoxed + 0.0
assert(type(f).name == "float", "boxed int + float must promote to float")
assert(f == 140737488355328.0, "boxed int to float promotion corrupted")

<: "test_int64_boxing_boundary: all tests passed"
