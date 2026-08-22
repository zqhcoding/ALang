# Test array ndarray methods - SPEC 12.3.5
# Focused on edge cases not covered by test_array_module.al
import array
import math

function approx(a, b) {
    return math.fabs(a - b) < 0.0001
}

# --- toList on various shapes ---

# 1D toList returns flat list of floats
v = array.ndarray([1, 2, 3])
lv = v.toList()
assert(type(lv).name == "list")
assert(lv.len == 3)
assert(approx(lv[0], 1.0))
assert(approx(lv[2], 3.0))

# 2D toList returns nested list
m = array.ndarray([[1, 2], [3, 4]])
lm = m.toList()
assert(lm.len == 2)
assert(lm[0].len == 2)
assert(approx(lm[0][0], 1.0))
assert(approx(lm[1][1], 4.0))

# --- matmul edge cases ---

# 1D x 1D = scalar
s = array.ndarray([1, 2, 3]).matmul(array.ndarray([4, 5, 6]))
# 1*4 + 2*5 + 3*6 = 4 + 10 + 18 = 32
assert(approx(s, 32.0))

# 2D x 2D = matrix (square result)
a = array.ndarray([[1, 2], [3, 4]])
b = array.ndarray([[5, 6], [7, 8]])
c = a.matmul(b)
# [1*5+2*7, 1*6+2*8] = [19, 22]
# [3*5+4*7, 3*6+4*8] = [43, 50]
assert(c.shape[0] == 2)
assert(c.shape[1] == 2)
assert(approx(c.toList()[0][0], 19.0))
assert(approx(c.toList()[0][1], 22.0))
assert(approx(c.toList()[1][0], 43.0))
assert(approx(c.toList()[1][1], 50.0))

# matmul with identity matrix = no change
id2 = array.eye(2)
result = a.matmul(id2)
assert(approx(result.toList()[0][0], 1.0))
assert(approx(result.toList()[1][1], 4.0))

# dot is alias of matmul
d = array.ndarray([1, 2, 3]).dot(array.ndarray([4, 5, 6]))
assert(approx(d, 32.0))

# --- transpose ---

# 2D transpose swaps rows/cols
m23 = array.ndarray([[1, 2, 3], [4, 5, 6]])
t = m23.transpose()
assert(t.shape[0] == 3)
assert(t.shape[1] == 2)
assert(approx(t.toList()[0][0], 1.0))
assert(approx(t.toList()[0][1], 4.0))
assert(approx(t.toList()[2][1], 6.0))

# 1D transpose returns same values (copy)
v1 = array.ndarray([1, 2, 3])
vt = v1.transpose()
assert(vt.size == 3)
assert(approx(vt.toList()[0], 1.0))
assert(approx(vt.toList()[2], 3.0))

# Double transpose = original
tt = m23.transpose().transpose()
assert(tt.shape[0] == 2)
assert(tt.shape[1] == 3)
assert(approx(tt.toList()[0][0], 1.0))

# --- reshape ---

# 1D -> 2D
r1 = array.arange(6).reshape(2, 3)
assert(r1.ndim == 2)
assert(r1.shape[0] == 2)
assert(r1.shape[1] == 3)
assert(approx(r1.toList()[0][0], 0.0))
assert(approx(r1.toList()[1][2], 5.0))

# 2D -> 1D (reshape to (1, n) or similar)
# Note: reshape to (n,) is 1D; reshape to (1, n) is 2D
r2 = array.arange(6).reshape(6, 1)
assert(r2.ndim == 2)
assert(r2.shape[0] == 6)
assert(r2.shape[1] == 1)

# Auto-infer rows
r3 = array.arange(6).reshape(-1, 2)
assert(r3.shape[0] == 3)
assert(r3.shape[1] == 2)

# Auto-infer cols
r4 = array.arange(6).reshape(2, -1)
assert(r4.shape[0] == 2)
assert(r4.shape[1] == 3)

# --- reductions ---

m_neg = array.ndarray([[-1.0, 2.0], [3.0, -4.0]])
assert(approx(m_neg.sum(), 0.0))
assert(approx(m_neg.mean(), 0.0))
assert(approx(m_neg.max(), 3.0))
assert(approx(m_neg.min(), -4.0))

# 1D reductions
v1d = array.ndarray([1.5, 2.5, 3.5])
assert(approx(v1d.sum(), 7.5))
assert(approx(v1d.mean(), 2.5))
assert(approx(v1d.max(), 3.5))
assert(approx(v1d.min(), 1.5))

# --- abs / sqrt ---

abs_result = m_neg.abs()
assert(approx(abs_result.toList()[0][0], 1.0))
assert(approx(abs_result.toList()[0][1], 2.0))
assert(approx(abs_result.toList()[1][0], 3.0))
assert(approx(abs_result.toList()[1][1], 4.0))

sqrt_v = array.ndarray([1.0, 4.0, 9.0, 16.0]).sqrt()
assert(approx(sqrt_v.toList()[0], 1.0))
assert(approx(sqrt_v.toList()[1], 2.0))
assert(approx(sqrt_v.toList()[2], 3.0))
assert(approx(sqrt_v.toList()[3], 4.0))

# sqrt on 2D
sqrt_m = array.ndarray([[1.0, 4.0], [9.0, 16.0]]).sqrt()
assert(approx(sqrt_m.toList()[0][0], 1.0))
assert(approx(sqrt_m.toList()[1][1], 4.0))

# --- add/sub/mul/div with various arg types ---

# Scalar ops
m2 = array.ndarray([[1, 2], [3, 4]])
add_s = m2.add(10)
assert(approx(add_s.toList()[0][0], 11.0))
assert(approx(add_s.toList()[1][1], 14.0))

sub_s = m2.sub(1)
assert(approx(sub_s.toList()[0][0], 0.0))
assert(approx(sub_s.toList()[1][1], 3.0))

mul_s = m2.mul(2)
assert(approx(mul_s.toList()[0][0], 2.0))
assert(approx(mul_s.toList()[1][1], 8.0))

div_s = m2.div(2)
assert(approx(div_s.toList()[0][0], 0.5))
assert(approx(div_s.toList()[1][1], 2.0))

# Float scalar ops
add_f = m2.add(0.5)
assert(approx(add_f.toList()[0][0], 1.5))

# Same-shape array ops
other = array.ndarray([[10, 20], [30, 40]])
add_a = m2.add(other)
assert(approx(add_a.toList()[0][0], 11.0))
assert(approx(add_a.toList()[1][1], 44.0))

# Row broadcast: (2,2) op (2,)
row = array.ndarray([10, 20])
add_r = m2.add(row)
assert(approx(add_r.toList()[0][0], 11.0))
assert(approx(add_r.toList()[0][1], 22.0))
assert(approx(add_r.toList()[1][0], 13.0))
assert(approx(add_r.toList()[1][1], 24.0))

# 1D elementwise
v1d_a = array.ndarray([1, 2, 3])
v1d_b = array.ndarray([10, 20, 30])
add_1d = v1d_a.add(v1d_b)
assert(approx(add_1d.toList()[0], 11.0))
assert(approx(add_1d.toList()[2], 33.0))

# --- inverse / det ---

# Inverse of 2x2
inv = m2.inverse()
chk = m2.matmul(inv)
assert(approx(chk.toList()[0][0], 1.0))
assert(approx(chk.toList()[0][1], 0.0))
assert(approx(chk.toList()[1][0], 0.0))
assert(approx(chk.toList()[1][1], 1.0))

# Det of 2x2: det([[1,2],[3,4]]) = 1*4 - 2*3 = -2
det2 = m2.det()
assert(approx(det2, -2.0))

# Det of 3x3
det3 = array.ndarray([[1, 2, 3], [0, 1, 4], [5, 6, 0]]).det()
# 1*(1*0-4*6) - 2*(0*0-4*5) + 3*(0*6-1*5) = -24 + 40 - 15 = 1
assert(approx(det3, 1.0))

# Det of identity = 1
assert(approx(array.eye(3).det(), 1.0))

# Det of singular = 0
sing = array.ndarray([[1, 2], [2, 4]])
assert(approx(sing.det(), 0.0))

# Inverse of identity = identity
inv_i = array.eye(2).inverse()
assert(approx(inv_i.toList()[0][0], 1.0))
assert(approx(inv_i.toList()[0][1], 0.0))

print("test_array_methods: PASS")
