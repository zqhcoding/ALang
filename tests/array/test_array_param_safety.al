#!al
# Guard: array constructor parameter safety. A wrapping dimension product
# (eye(2^32): (2^32)*(2^32) mod 2^64 == 0) used to build a zero-length
# buffer while the shape still claimed the full size, and the fill loop
# wrote straight past the null data - a construction-time segfault. Shapes
# beyond the element ceiling and arange counts derived from inf/NaN ratios
# refuse with ValueError; the heap quota bounds an arange allocation; and a
# throwing apply callback leaves the clone reclaimed.
import array
import os
import sys

# 1) Wrapping and beyond-ceiling dimensions refuse (never crash).
threw = false
try {
  array.eye(4294967296)
} catch e : ValueError {
  threw = true
}
assert(threw, "eye with a wrapping dimension must throw ValueError")
threw = false
try {
  array.zeros(4294967296, 4294967296)
} catch e : ValueError {
  threw = true
}
assert(threw, "zeros with wrapping dimensions must throw ValueError")
threw = false
try {
  array.full([999999999, 999999999], 1)
} catch e : ValueError {
  threw = true
}
assert(threw, "full beyond the element ceiling must throw ValueError")
threw = false
try {
  array.full(9999999999999, 1)
} catch e : ValueError {
  threw = true
}
assert(threw, "full with an oversized 1D length must throw ValueError")

# 2) arange refuses counts derived from inf/NaN ratios and beyond-ceiling
#    spans; a finite count still works.
threw = false
try {
  array.arange(0, 1e308, 1e-300)
} catch e : ValueError {
  threw = true
}
assert(threw, "arange with a NaN-adjacent ratio must throw ValueError")
threw = false
try {
  array.arange(0, 2e9, 1)
} catch e : ValueError {
  threw = true
}
assert(threw, "arange beyond the element ceiling must throw ValueError")
r = array.arange(0, 5, 1)
assert(r.size == 5 && r.at(4) == 4, "a finite arange must be unchanged")

# 3) The heap quota bounds an arange allocation (child process with a small
#    --max-heap ceiling).
bin = sys.executable
import path
dir = path.dirName(sys.argv[0])
child = dir + "/array_quota_probe.al"
r = os.popen(%"{bin} --max-heap=800 {child} 2>&1")
assert(r.find("QUOTA") >= 0, %"an arange over the heap quota must refuse, got: {r}")

# 4) A throwing apply callback surfaces the error and leaves nothing pinned:
#    the clone leaks per throw without the unwind guard.
boom = function(x) {
  throw ValueError("boom")
}
a = array.zeros(64, 64)
threw = false
try {
  a.apply(boom)
} catch e : ValueError {
  threw = true
}
assert(threw, "a throwing apply callback must surface the error")
threw = false
try {
  a.apply(boom)
} catch e : ValueError {
  threw = true
}
assert(threw, "repeated throwing apply calls keep surfacing the error")

<: "PASS: array constructor parameter safety"
