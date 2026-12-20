#!al
# Guard: the camelCase spellings of the classification names behave
# identically to their snake_case originals, which stay as aliases (the
# snake_case forms predate the naming rule; module functions must be camelCase).
import math

assert(math.isInf(math.inf) == true)
assert(math.isInf(1.0) == false)
assert(math.isNaN(math.nan) == true)
assert(math.isNaN(1.0) == false)
assert(math.isFinite(1.0) == true)
assert(math.isFinite(math.inf) == false)

# alias identity: the pairs agree on every probe value
probes = [0, 1, -1, 0.5, math.inf, -math.inf, math.nan]
for p : probes {
    assert(math.isInf(p) == math.isinf(p), "isInf matches isinf")
    assert(math.isNaN(p) == math.isnan(p), "isNaN matches isnan")
    assert(math.isFinite(p) == math.isfinite(p), "isFinite matches isfinite")
}

# the originals are unchanged
assert(math.isinf(math.inf) == true)
assert(math.isnan(math.nan) == true)

<: "math-aliases PASS"
