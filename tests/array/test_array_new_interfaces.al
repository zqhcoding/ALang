# SPEC §12.3.5: array new interfaces - linspace, diag, full, identity, fromBytes, .T, norm, trace, etc.
# TODO: impl pending - all tests RED until new interfaces are implemented
import array

# Test 1: linspace
a = array.linspace(0, 1, 5)
lst = a.toList()
assert(lst.len == 5)
assert(lst[0] == 0.0)
assert(lst[4] == 1.0)

# Test 2: diag
d = array.diag([1, 2, 3])
lst = d.toList()
assert(lst[0][0] == 1.0)
assert(lst[1][1] == 2.0)
assert(lst[2][2] == 3.0)
assert(lst[0][1] == 0.0)

# Test 3: full
a = array.full(3, 7.5)
lst = a.toList()
assert(lst.len == 3)
assert(lst[0] == 7.5)
assert(lst[2] == 7.5)

# Test 4: full with 2D shape
a = array.full([2, 2], -1)
lst = a.toList()
assert(lst[0][0] == -1.0)
assert(lst[1][1] == -1.0)

# Test 5: identity (alias for eye)
I = array.identity(3)
assert(I.toList()[0][0] == 1.0)
assert(I.toList()[0][1] == 0.0)
assert(I.toList()[1][1] == 1.0)

# Test 6: .T attribute (transpose)
m = array.ndarray([[1, 2, 3], [4, 5, 6]])
t = m.T
assert(t.shape[0] == 3)  # transposed: 3x2
assert(t.shape[1] == 2)
assert(t.toList()[0][0] == 1.0)
assert(t.toList()[0][1] == 4.0)  # was [1][0] before transpose

# Test 7: norm (L2 Euclidean)
v = array.ndarray([3, 4])
assert(v.norm(2) == 5.0)
assert(v.norm(1) == 7.0)  # L1 norm = |3| + |4|

# Test 8: trace
m = array.ndarray([[1, 2], [3, 4]])
assert(m.trace() == 5.0)  # 1 + 4

# Test 9: fill
a = array.zeros(5)
a.fill(42)
lst = a.toList()
assert(lst[0] == 42.0)
assert(lst[4] == 42.0)

# Test 10: flatten
m = array.ndarray([[1, 2], [3, 4]])
flat = m.flatten()
assert(flat.shape[0] == 4)
assert(flat.toList()[0] == 1.0)
assert(flat.toList()[3] == 4.0)

# Test 11: copy
a = array.ndarray([1, 2, 3])
b = a.copy()
a.fill(0)
assert(b.toList()[0] == 1.0, "copy should be independent")
assert(b.toList()[1] == 2.0)

# Test 12: at (element access)
m = array.ndarray([[1, 2], [3, 4]])
assert(m.at(0, 0) == 1.0)
assert(m.at(1, 1) == 4.0)

# Test 13: set (element assignment)
m = array.ndarray([[1, 2], [3, 4]])
m.set(0, 0, 99)
assert(m.at(0, 0) == 99.0)

# Test 14: row and col
m = array.ndarray([[1, 2, 3], [4, 5, 6]])
row0 = m.row(0)
assert(row0.toList().len == 3)
assert(row0.toList()[0] == 1.0)

col1 = m.col(1)
assert(col1.toList().len == 2)
assert(col1.toList()[0] == 2.0)
assert(col1.toList()[1] == 5.0)

# Test 15: apply (element-wise function)
# NOTE: uses a named function - anonymous `function(x) {...}` expressions are
# not yet supported by the parser (language gap, tracked separately)
function Square(x) { return x * x }
a = array.ndarray([1, 2, 3])
squared = a.apply(Square)
lst = squared.toList()
assert(lst[0] == 1.0)
assert(lst[1] == 4.0)
assert(lst[2] == 9.0)

print("test_array_new_interfaces: all tests passed")
