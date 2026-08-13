#!al
# Test array module (native ndarray)
# Construction, properties, elementwise ops, broadcasting, reductions,
# linear algebra (matmul/dot/transpose/inverse/det), and error handling.

import array
import math

function approx(a, b) {
  return math.fabs(a - b) < 0.0001
}

function Pass(msg) {
  <: "  PASS: "
  <: msg
  <: "\n"
}

<: "=== array.ndarray construction ===\n"

m2 = array.ndarray([[1, 2], [3, 4]])
assert(m2.ndim == 2)
assert(m2.size == 4)
assert(m2.shape[0] == 2)
assert(m2.shape[1] == 2)
assert(m2.dtype == "float64")
Pass("2D ndarray properties")

v = array.ndarray([1, 2, 3])
assert(v.ndim == 1)
assert(v.size == 3)
assert(v.shape[0] == 3)
Pass("1D ndarray properties")

m23 = array.ndarray([[1, 2, 3], [4, 5, 6]])
assert(m23.shape[0] == 2 && m23.shape[1] == 3)
Pass("non-square matrix")

<: "=== toList roundtrip ===\n"
assert(m2.toList()[0][0] == 1.0)
assert(m2.toList()[0][1] == 2.0)
assert(m2.toList()[1][0] == 3.0)
assert(m2.toList()[1][1] == 4.0)
assert(v.toList()[0] == 1.0 && v.toList()[2] == 3.0)
Pass("toList roundtrip 2D/1D")

<: "=== zeros / ones / eye / arange ===\n"
z = array.zeros(2, 3)
assert(z.ndim == 2 && z.shape[0] == 2 && z.shape[1] == 3)
assert(z.sum() == 0.0)
Pass("zeros(2,3)")

o = array.ones(2, 2)
assert(o.sum() == 4.0 && o.toList()[0][0] == 1.0)
Pass("ones(2,2)")

z1 = array.zeros(4)
assert(z1.ndim == 1 && z1.size == 4)
Pass("zeros(4) 1D")

e = array.eye(3)
assert(e.shape[0] == 3 && e.shape[1] == 3)
assert(e.toList()[0][0] == 1.0 && e.toList()[0][1] == 0.0)
assert(e.toList()[1][1] == 1.0 && e.toList()[2][2] == 1.0)
assert(e.toList()[2][0] == 0.0)
Pass("eye(3) identity")

r = array.arange(5)
assert(r.ndim == 1 && r.size == 5)
assert(r.toList()[0] == 0.0 && r.toList()[4] == 4.0)
Pass("arange(5)")

r2 = array.arange(1, 7)
assert(r2.toList()[0] == 1.0 && r2.toList()[5] == 6.0 && r2.size == 6)
Pass("arange(1,7)")

r3 = array.arange(0, 10, 2)
assert(r3.size == 5 && r3.toList()[4] == 8.0)
Pass("arange(0,10,2)")

r4 = array.arange(5, 1, -2)
assert(r4.size == 2 && r4.toList()[0] == 5.0 && r4.toList()[1] == 3.0)
Pass("arange(5,1,-2)")

zl = array.zeros_like(m2)
assert(zl.shape[0] == 2 && zl.shape[1] == 2 && zl.sum() == 0.0)
ol = array.ones_like(m23)
assert(ol.shape[0] == 2 && ol.shape[1] == 3 && ol.sum() == 6.0)
Pass("zeros_like / ones_like")

<: "=== matmul ===\n"
a = array.ndarray([[1, 2, 3], [4, 5, 6]])
b = array.ndarray([[7, 8], [9, 10], [11, 12]])
c = a.matmul(b)
assert(c.shape[0] == 2 && c.shape[1] == 2)
assert(c.toList()[0][0] == 58.0)
assert(c.toList()[0][1] == 64.0)
assert(c.toList()[1][0] == 139.0)
assert(c.toList()[1][1] == 154.0)
Pass("2D matmul")

s = array.ndarray([1, 2, 3]).matmul(array.ndarray([4, 5, 6]))
assert(approx(s, 32.0))
Pass("1D x 1D matmul -> scalar")

mv = a.matmul(array.ndarray([1, 2, 3]))
assert(mv.ndim == 1 && mv.size == 2)
assert(mv.toList()[0] == 14.0 && mv.toList()[1] == 32.0)
Pass("2D x 1D matmul -> vector")

vm = array.ndarray([1, 2, 3]).matmul(b)
assert(vm.ndim == 1 && vm.size == 2)
assert(vm.toList()[0] == 58.0 && vm.toList()[1] == 64.0)
Pass("1D x 2D matmul -> vector")

d = array.ndarray([1, 2, 3]).dot(array.ndarray([4, 5, 6]))
assert(approx(d, 32.0))
Pass("dot")

<: "=== elementwise + broadcasting ===\n"
ad = m2.add(10)
assert(ad.toList()[0][0] == 11.0 && ad.toList()[1][1] == 14.0)
Pass("add scalar")

su = m2.sub(1)
assert(su.toList()[0][0] == 0.0 && su.toList()[1][1] == 3.0)
Pass("sub scalar")

mu = m2.mul(3)
assert(mu.toList()[0][0] == 3.0 && mu.toList()[1][1] == 12.0)
Pass("mul scalar")

di = m2.div(2)
assert(approx(di.toList()[0][0], 0.5) && approx(di.toList()[1][1], 2.0))
Pass("div scalar")

# elementwise same-shape array
eadd = m2.add(array.ndarray([[10, 20], [30, 40]]))
assert(eadd.toList()[1][1] == 44.0)
Pass("add same-shape array")

# row broadcast: (2,2) op 1D (2,)
rowadd = m2.add(array.ndarray([10, 20]))
assert(rowadd.toList()[0][0] == 11.0 && rowadd.toList()[0][1] == 22.0)
assert(rowadd.toList()[1][0] == 13.0 && rowadd.toList()[1][1] == 24.0)
Pass("add 1D row broadcast")

rowmul = m2.mul(array.ndarray([2, 3]))
assert(rowmul.toList()[0][0] == 2.0 && rowmul.toList()[1][1] == 12.0)
Pass("mul 1D row broadcast")

vadd = v.add(array.ndarray([10, 20, 30]))
assert(vadd.toList()[0] == 11.0 && vadd.toList()[2] == 33.0)
Pass("add 1D elementwise")

<: "=== reductions ===\n"
mneg = array.ndarray([[-1.0, 2.0], [3.0, -4.0]])
assert(approx(mneg.sum(), 0.0))
assert(approx(mneg.mean(), 0.0))
assert(approx(mneg.max(), 3.0))
assert(approx(mneg.min(), -4.0))
Pass("sum/mean/max/min")

am = array.ndarray([[-3.0, -1.0], [2.0, 4.0]])
assert(am.abs().toList()[0][0] == 3.0 && am.abs().toList()[1][1] == 4.0)
Pass("abs")

sq = array.ndarray([1.0, 4.0, 9.0]).sqrt()
assert(approx(sq.toList()[0], 1.0))
assert(approx(sq.toList()[1], 2.0))
assert(approx(sq.toList()[2], 3.0))
Pass("sqrt")

<: "=== transpose / reshape ===\n"
t = m23.transpose()
assert(t.shape[0] == 3 && t.shape[1] == 2)
assert(t.toList()[0][0] == 1.0 && t.toList()[0][1] == 4.0)
assert(t.toList()[2][1] == 6.0)
Pass("transpose 2D")

tv = v.transpose()
assert(tv.size == 3 && tv.toList()[2] == 3.0)
Pass("transpose 1D identity")

rs = array.arange(6).reshape(2, 3)
assert(rs.ndim == 2 && rs.shape[0] == 2 && rs.shape[1] == 3)
assert(rs.toList()[0][2] == 2.0 && rs.toList()[1][0] == 3.0)
Pass("reshape 1D -> 2D")

rs2 = array.arange(6).reshape(-1, 2)
assert(rs2.shape[0] == 3 && rs2.shape[1] == 2)
Pass("reshape auto rows (-1, 2)")

rs3 = array.arange(6).reshape(2, -1)
assert(rs3.shape[0] == 2 && rs3.shape[1] == 3)
Pass("reshape auto cols (2, -1)")

<: "=== inverse / det ===\n"
inv = m2.inverse()
# A * A^-1 == I
chk = m2.matmul(inv)
assert(approx(chk.toList()[0][0], 1.0))
assert(approx(chk.toList()[0][1], 0.0))
assert(approx(chk.toList()[1][0], 0.0))
assert(approx(chk.toList()[1][1], 1.0))
Pass("inverse A * A^-1 == I")

det2 = m2.det()
assert(approx(det2, -2.0))
Pass("det 2x2")

det3 = array.ndarray([[1, 2, 3], [0, 1, 4], [5, 6, 0]]).det()
# det = 1*(1*0-4*6) - 2*(0*0-4*5) + 3*(0*6-1*5) = -24 + 40 - 15 = 1
assert(approx(det3, 1.0))
Pass("det 3x3")

sing = array.ndarray([[1, 2], [2, 4]])
assert(approx(sing.det(), 0.0))
Pass("det singular == 0")

<: "=== error handling ===\n"
caught = false
try {
  a.matmul(array.ndarray([[1, 2], [3, 4]]))
} catch e {
  caught = true
}
assert(caught)
Pass("matmul inner dim mismatch throws")

caught = false
try {
  array.ndarray([[1, 2], [3]])
} catch e {
  caught = true
}
assert(caught)
Pass("non-rectangular input throws")

caught = false
try {
  array.ndarray([[1, "a"], [2, 3]])
} catch e {
  caught = true
}
assert(caught)
Pass("non-numeric 2D element throws")

caught = false
try {
  array.ndarray([1, "a", 3])
} catch e {
  caught = true
}
assert(caught)
Pass("non-numeric 1D element throws")

caught = false
try {
  sing.inverse()
} catch e {
  caught = true
}
assert(caught)
Pass("singular inverse throws")

caught = false
try {
  m2.add(array.ndarray([[1, 2], [3, 4], [5, 6]]))
} catch e {
  caught = true
}
assert(caught)
Pass("shape mismatch add throws")

caught = false
try {
  array.zeros(0, 3)
} catch e {
  caught = true
}
assert(caught)
Pass("invalid dims throws")

caught = false
try {
  array.eye(0)
} catch e {
  caught = true
}
assert(caught)
Pass("eye(0) throws")

caught = false
try {
  array.arange(0, 10, 0)
} catch e {
  caught = true
}
assert(caught)
Pass("arange step 0 throws")

caught = false
try {
  array.arange(4).reshape(2, 3)
} catch e {
  caught = true
}
assert(caught)
Pass("reshape size mismatch throws")

<: "\n=== All Array Module Tests Completed ===\n"
