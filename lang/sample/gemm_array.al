#!al
# gemm_array.al - GEMM with the native array module: C = A x B (MxK @ KxN -> MxN)
# Uses the same data as gemm.al; results are cross-checked against the list
# based MultiplyMatrices() to prove the ndarray path agrees with the naive one.

import array

# A: 4x5
a = array.ndarray([
  [1, 2, 3, 4, 5],
  [6, 7, 8, 9, 10],
  [11, 12, 13, 14, 15],
  [16, 17, 18, 19, 20]
])

# B: 5x4
b = array.ndarray([
  [1, 2, 3, 4],
  [2, 3, 4, 5],
  [3, 4, 5, 6],
  [4, 5, 6, 7],
  [5, 6, 7, 8]
])

c = a.matmul(b)

<: %"a.shape = {a.shape}\n"
<: %"b.shape = {b.shape}\n"
<: %"c.shape = {c.shape}\n"
<: %"c = {c.toList()}\n"

# Cross-check against the naive list implementation from gemm.al
function MultiplyMatrices(x, y) {
  m = x.len
  if m == 0 || y.len == 0 {
    return void
  }
  k = x[0].len
  if y.len != k {
    return void
  }
  n = y[0].len
  result = []
  for i : range(m) {
    row = []
    for j : range(n) {
      acc = 0.0 : float
      for l : range(k) {
        acc += x[i][l] * y[l][j]
      }
      row.append(acc)
    }
    result.append(row)
  }
  return result
}

expected = MultiplyMatrices(a.toList(), b.toList())
got = c.toList()

for i : range(4) {
  for j : range(4) {
    assert(got[i][j] == expected[i][j])
  }
}

# Spot-check individual entries (same values as gemm.al)
assert(got[0][0] == 55)
assert(got[0][3] == 100)
assert(got[1][2] == 210)
assert(got[3][0] == 280)
assert(got[3][3] == 550)

# Shape/property sanity
assert(c.ndim == 2)
assert(c.size == 16)
assert(c.shape[0] == 4)
assert(c.shape[1] == 4)
assert(c.dtype == "float64")

<: "GEMM PASS: ndarray matmul agrees with naive list implementation\n"
