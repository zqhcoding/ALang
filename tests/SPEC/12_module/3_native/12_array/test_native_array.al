#!al
# SPEC §12.3.5 array module validation
import array

# Module is loaded as object
assert(type(array).name == "object")

# ndarray construction from list
v = array.ndarray([1, 2, 3])
assert(v.ndim == 1)
assert(v.size == 3)
assert(v.shape[0] == 3)
assert(v.dtype == "float64")

# 2D ndarray
m = array.ndarray([[1, 2], [3, 4]])
assert(m.ndim == 2)
assert(m.shape[0] == 2)
assert(m.shape[1] == 2)
assert(m.size == 4)

# toList round-trip
assert(v.toList()[0] == 1.0)
assert(m.toList()[0][0] == 1.0)
assert(m.toList()[1][1] == 4.0)

# zeros / ones
z = array.zeros(2, 3)
assert(z.shape[0] == 2 && z.shape[1] == 3)
assert(z.sum() == 0.0)

o = array.ones(3)
assert(o.size == 3)
assert(o.sum() == 3.0)

# eye (identity)
e = array.eye(3)
assert(e.shape[0] == 3 && e.shape[1] == 3)
assert(e.toList()[0][0] == 1.0)
assert(e.toList()[0][1] == 0.0)

# arange
r1 = array.arange(5)
assert(r1.size == 5)
assert(r1.toList()[0] == 0.0)
assert(r1.toList()[4] == 4.0)

r2 = array.arange(1, 4)
assert(r2.toList()[0] == 1.0)
assert(r2.toList()[2] == 3.0)

r3 = array.arange(0, 10, 2)
assert(r3.size == 5)
assert(r3.toList()[4] == 8.0)

# zerosLike / onesLike
zl = array.zerosLike(m)
assert(zl.shape[0] == 2 && zl.shape[1] == 2)
assert(zl.sum() == 0.0)

ol = array.onesLike(m)
assert(ol.sum() == 4.0)

# matmul
a = array.ndarray([[1, 2, 3], [4, 5, 6]])
b = array.ndarray([[7, 8], [9, 10], [11, 12]])
c = a.matmul(b)
assert(c.shape[0] == 2 && c.shape[1] == 2)
assert(c.toList()[0][0] == 58.0)

# dot (alias of matmul)
d = array.ndarray([1, 2, 3]).dot(array.ndarray([4, 5, 6]))
assert(d == 32.0)

# transpose
t = a.transpose()
assert(t.shape[0] == 3 && t.shape[1] == 2)

# reshape
rs = array.arange(6).reshape(2, 3)
assert(rs.shape[0] == 2 && rs.shape[1] == 3)

# add/sub/mul/div (scalar and array)
add_s = m.add(10)
assert(add_s.toList()[0][0] == 11.0)
mul_s = m.mul(2)
assert(mul_s.toList()[1][1] == 8.0)

# reductions
assert(m.sum() == 10.0)
assert(m.mean() == 2.5)
assert(m.max() == 4.0)
assert(m.min() == 1.0)

# abs / sqrt
mneg = array.ndarray([[-1.0, 2.0], [3.0, -4.0]])
assert(mneg.abs().toList()[0][0] == 1.0)

sq = array.ndarray([1.0, 4.0, 9.0]).sqrt()
assert(sq.toList()[1] == 2.0)

# inverse / det
m2 = array.ndarray([[1, 2], [3, 4]])
inv = m2.inverse()
chk = m2.matmul(inv)
assert(chk.toList()[0][0] == 1.0)
assert(m2.det() == -2.0)

# error paths
caught = false
try {
    a.matmul(array.ndarray([[1, 2], [3, 4]]))
} catch e {
    caught = true
}
assert(caught)

caught = false
try {
    array.arange(0, 10, 0)
} catch e {
    caught = true
}
assert(caught)
