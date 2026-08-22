# Test array ndarray attributes - SPEC 12.3.5
import array

# --- shape ---

# 1D vector shape
v = array.ndarray([1, 2, 3])
s = v.shape
assert(type(s).name == "list")
assert(s.len == 1)
assert(s[0] == 3)

# 2D matrix shape
m = array.ndarray([[1, 2, 3], [4, 5, 6]])
sm = m.shape
assert(type(sm).name == "list")
assert(sm.len == 2)
assert(sm[0] == 2)
assert(sm[1] == 3)

# Square matrix shape
sq = array.ndarray([[1, 2], [3, 4]])
ssq = sq.shape
assert(ssq[0] == 2)
assert(ssq[1] == 2)

# --- ndim ---

assert(v.ndim == 1)
assert(m.ndim == 2)
assert(sq.ndim == 2)

# Single-element 1D
v1 = array.ndarray([42])
assert(v1.ndim == 1)
assert(v1.shape[0] == 1)

# Single-element 2D (1x1)
m1 = array.ndarray([[42]])
assert(m1.ndim == 2)
assert(m1.shape[0] == 1)
assert(m1.shape[1] == 1)

# --- size ---

assert(v.size == 3)
assert(m.size == 6)
assert(sq.size == 4)
assert(v1.size == 1)
assert(m1.size == 1)

# size from constructors
assert(array.zeros(5).size == 5)
assert(array.zeros(2, 3).size == 6)
assert(array.ones(4).size == 4)
assert(array.eye(3).size == 9)
assert(array.arange(10).size == 10)
assert(array.arange(0, 10, 2).size == 5)

# --- dtype ---

# All ndarrays have dtype "float64"
assert(v.dtype == "float64")
assert(m.dtype == "float64")
assert(sq.dtype == "float64")
assert(array.zeros(3).dtype == "float64")
assert(array.eye(2).dtype == "float64")
assert(array.arange(5).dtype == "float64")

# dtype is a string
assert(type(v.dtype).name == "str")

# --- attribute access via dict-like syntax ---
# (attributes are accessed via .attr, not subscript)

# Verify attributes are not methods (no parens needed)
shape_val = v.shape
ndim_val = v.ndim
size_val = v.size
dtype_val = v.dtype
assert(shape_val[0] == 3)
assert(ndim_val == 1)
assert(size_val == 3)
assert(dtype_val == "float64")

print("test_array_attrs: PASS")
