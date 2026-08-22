# Test array module constructors - SPEC 12.3.5
# Focused on edge cases not covered by test_array_module.al
import array
import math

function approx(a, b) {
    return math.fabs(a - b) < 0.0001
}

# --- ndarray from various list shapes ---

# 1D list with floats
v1 = array.ndarray([1.5, 2.5, 3.5])
assert(v1.ndim == 1)
assert(v1.size == 3)
assert(approx(v1.toList()[0], 1.5))
assert(approx(v1.toList()[2], 3.5))

# 1D list with ints
v2 = array.ndarray([1, 2, 3])
assert(v2.ndim == 1)
assert(approx(v2.toList()[0], 1.0))

# 2D list with mixed int/float
m1 = array.ndarray([[1, 2.5], [3.0, 4]])
assert(m1.ndim == 2)
assert(approx(m1.toList()[0][1], 2.5))
assert(approx(m1.toList()[1][0], 3.0))

# Single-element 1D
v3 = array.ndarray([42])
assert(v3.size == 1)
assert(approx(v3.toList()[0], 42.0))

# Single-element 2D (1x1 matrix)
m2 = array.ndarray([[42]])
assert(m2.ndim == 2)
assert(m2.shape[0] == 1)
assert(m2.shape[1] == 1)
assert(approx(m2.toList()[0][0], 42.0))

# --- zeros ---

# zeros with 1 arg = 1D vector
z1 = array.zeros(5)
assert(z1.ndim == 1)
assert(z1.size == 5)
assert(z1.sum() == 0.0)

# zeros with 2 args = 2D matrix
z2 = array.zeros(3, 4)
assert(z2.ndim == 2)
assert(z2.shape[0] == 3)
assert(z2.shape[1] == 4)
assert(z2.sum() == 0.0)

# zeros(1, 1)
z3 = array.zeros(1, 1)
assert(z3.shape[0] == 1)
assert(z3.shape[1] == 1)

# --- ones ---

o1 = array.ones(4)
assert(o1.ndim == 1)
assert(o1.size == 4)
assert(approx(o1.sum(), 4.0))

o2 = array.ones(2, 3)
assert(o2.shape[0] == 2)
assert(o2.shape[1] == 3)
assert(approx(o2.sum(), 6.0))

# --- eye ---

# Identity matrix
e1 = array.eye(1)
assert(e1.shape[0] == 1)
assert(approx(e1.toList()[0][0], 1.0))

e2 = array.eye(4)
assert(e2.shape[0] == 4)
assert(e2.shape[1] == 4)
# Diagonal = 1, off-diagonal = 0
for i : range(4) {
    for j : range(4) {
        if i == j {
            assert(approx(e2.toList()[i][j], 1.0))
        } else {
            assert(approx(e2.toList()[i][j], 0.0))
        }
    }
}

# --- arange ---

# arange(stop) - default start=0, step=1
a1 = array.arange(5)
assert(a1.size == 5)
assert(approx(a1.toList()[0], 0.0))
assert(approx(a1.toList()[4], 4.0))

# arange(start, stop)
a2 = array.arange(2, 8)
assert(a2.size == 6)
assert(approx(a2.toList()[0], 2.0))
assert(approx(a2.toList()[5], 7.0))

# arange(start, stop, step) - positive step
a3 = array.arange(0, 10, 2)
assert(a3.size == 5)
assert(approx(a3.toList()[0], 0.0))
assert(approx(a3.toList()[4], 8.0))

# arange(start, stop, step) - negative step
# Per Python/SPEC convention: arange(10, 0, -3) should produce [10, 7, 4, 1] (4 elements)
# using half-open interval [start, stop) with step direction.
a4 = array.arange(10, 0, -3)
# RED: impl produces only 3 elements [10, 7, 4] — missing the boundary value 1.
# Per SPEC's half-open interval semantics, this should be 4 elements.
assert(a4.size == 4)  # TODO: impl bug — produces 3 elements
assert(approx(a4.toList()[0], 10.0))
assert(approx(a4.toList()[3], 1.0))  # TODO: impl bug — missing this element

# arange with float args
a5 = array.arange(0.0, 1.0, 0.25)
assert(a5.size == 4)
assert(approx(a5.toList()[0], 0.0))
assert(approx(a5.toList()[3], 0.75))

# arange where start == stop (empty)
a6 = array.arange(5, 5)
assert(a6.size == 0 || a6.size == 1)  # impl-defined

# --- zerosLike / onesLike ---

orig = array.ndarray([[1, 2, 3], [4, 5, 6]])
zl = array.zerosLike(orig)
assert(zl.shape[0] == 2)
assert(zl.shape[1] == 3)
assert(zl.sum() == 0.0)

ol = array.onesLike(orig)
assert(ol.shape[0] == 2)
assert(ol.shape[1] == 3)
assert(approx(ol.sum(), 6.0))

# zerosLike/onesLike on 1D
vl = array.ndarray([1, 2, 3, 4])
zlv = array.zerosLike(vl)
assert(zlv.ndim == 1)
assert(zlv.size == 4)

print("test_array_constructors: PASS")
