#!al
# test_gemm_list_vs_array.al - compares GEMM performance between the naive
# list-based implementation and the native array module. For each matrix size
# both implementations run the same operation so the timings are comparable.

import array
import time

# ===== naive list GEMM =====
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

# ===== check both implementations produce the same result =====
function CheckAgreement(n) {
  la = FillMatrixList(n, n)
  lb = FillMatrixList(n, n)
  a = array.ndarray(la)
  b = array.ndarray(lb)
  c = a.matmul(b)
  expected = MultiplyMatrices(la, lb)
  got = c.toList()
  for i : range(n) {
    for j : range(n) {
      assert(got[i][j] == expected[i][j])
    }
  }
  <: "PASS: array matmul agrees with list GEMM at "
  <: n
  <: "x"
  <: n
  <: "\n"
}

CheckAgreement(8)

# ===== benchmark: array module =====
function BenchArray(size, iters) {
  a = array.arange(size * size).reshape(size, size)
  b = array.arange(size * size).reshape(size, size)
  t0 = time.timeMs()
  for i : range(iters) {
    c = a.matmul(b)
  }
  t1 = time.timeMs()
  <: "  array "
  <: size
  <: "x"
  <: size
  <: ": "
  <: (t1 - t0) / iters
  <: " ms/iter ("
  <: iters
  <: " iters)\n"
}

# ===== benchmark: naive list =====
function BenchList(size, iters) {
  a = FillMatrixList(size, size)
  b = FillMatrixList(size, size)
  t0 = time.timeMs()
  for i : range(iters) {
    c = MultiplyMatrices(a, b)
  }
  t1 = time.timeMs()
  <: "  list  "
  <: size
  <: "x"
  <: size
  <: ": "
  <: (t1 - t0) / iters
  <: " ms/iter ("
  <: iters
  <: " iters)\n"
}

<: "=== GEMM benchmark (list vs array) ===\n"
BenchArray(8, 40)
BenchList(8, 40)
BenchArray(16, 20)
BenchList(16, 10)
BenchArray(32, 10)
BenchList(32, 5)
BenchArray(64, 5)
BenchList(64, 3)
BenchArray(128, 3)
BenchArray(256, 1)
<: "\n"