#!al
# gemm.al - Naive GEMM: C = A x B (MxK @ KxN -> MxN)
#   c[i][j] = sum over l of a[i][l] * b[l][j]

function MultiplyMatrices(a, b) {
  m = a.len
  if m == 0 || b.len == 0 {
    return void
  }
  k = a[0].len
  if b.len != k {
    return void
  }
  n = b[0].len
  result = []
  for i : range(m) {
    row = []
    for j : range(n) {
      acc = 0.0 : float
      for l : range(k) {
        acc += a[i][l] * b[l][j]
      }
      row.append(acc)
    }
    result.append(row)
  }
  return result
}

function PrintMatrix(name, mat) {
  <: %"{name} = {mat}\n"
}

# A: 4x5
a = [
  [1, 2, 3, 4, 5],
  [6, 7, 8, 9, 10],
  [11, 12, 13, 14, 15],
  [16, 17, 18, 19, 20]
]

# B: 5x4
b = [
  [1, 2, 3, 4],
  [2, 3, 4, 5],
  [3, 4, 5, 6],
  [4, 5, 6, 7],
  [5, 6, 7, 8]
]

# C = A x B: 4x4, c[i][j] = row i of a dot column j of b (l = 0..4)
c = MultiplyMatrices(a, b)

PrintMatrix("a", a)
PrintMatrix("b", b)
PrintMatrix("c", c)

assert(c[0][0] == 55)   # a row 0 x b col 0
assert(c[0][1] == 70)   # a row 0 x b col 1
assert(c[0][2] == 85)   # a row 0 x b col 2
assert(c[0][3] == 100)  # a row 0 x b col 3
assert(c[1][0] == 130)  # a row 1 x b col 0
assert(c[1][1] == 170)  # a row 1 x b col 1
assert(c[1][2] == 210)  # a row 1 x b col 2
assert(c[1][3] == 250)  # a row 1 x b col 3
assert(c[2][0] == 205)  # a row 2 x b col 0
assert(c[2][1] == 270)  # a row 2 x b col 1
assert(c[2][2] == 335)  # a row 2 x b col 2
assert(c[2][3] == 400)  # a row 2 x b col 3
assert(c[3][0] == 280)  # a row 3 x b col 0
assert(c[3][1] == 370)  # a row 3 x b col 1
assert(c[3][2] == 460)  # a row 3 x b col 2
assert(c[3][3] == 550)  # a row 3 x b col 3

<: "GEMM PASS: all assertions hold\n"
