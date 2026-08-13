#!al
# test_list_gemm.al - naive matrix multiplication implemented with the builtin
# list type. Fills two square matrices and multiplies them at 64x64.

function MultiplyMatrices(list_a, list_b) {
  m = list_a.len
  k = list_a[0].len
  n = list_b[0].len
  result = []
  for i : range(m) {
    row = []
    for j : range(n) {
      acc = 0.0 : float
      for l : range(k) {
        acc += list_a[i][l] * list_b[l][j]
      }
      row.append(acc)
    }
    result.append(row)
  }
  return result
}

function FillMatrixList(rows, cols) {
  mat = []
  for i : range(rows) {
    row = []
    for j : range(cols) {
      row.append((i * 2 + j) * 1.0)
    }
    mat.append(row)
  }
  return mat
}

n = 64
a = FillMatrixList(n, n)
b = FillMatrixList(n, n)
c = MultiplyMatrices(a, b)
<: "GEMM result: "
<: n
<: "x"
<: n
<: " -> "
<: c.len
<: " rows\n"
<: "PASS: list GEMM at "
<: n
<: "x"
<: n
<: "\n"