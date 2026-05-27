# Benchmark: Mutual Recursion (cross-function calls)
# Tests function call overhead across 2/3/4/5/10 mutually recursive functions.
# Each function calls the next in a ring: f0 -> f1 -> ... -> f{N-1} -> f0.
#
# Uses shallow recursion (depth 20) called in a loop to accumulate total calls,
# avoiding Python/JS recursion limits while testing cross-function call path.

function m2_f0(n) { if n <= 0 { return 0 } return m2_f1(n - 1) + 1 }
function m2_f1(n) { if n <= 0 { return 0 } return m2_f0(n - 1) + 1 }

function m3_f0(n) { if n <= 0 { return 0 } return m3_f1(n - 1) + 1 }
function m3_f1(n) { if n <= 0 { return 0 } return m3_f2(n - 1) + 1 }
function m3_f2(n) { if n <= 0 { return 0 } return m3_f0(n - 1) + 1 }

function m4_f0(n) { if n <= 0 { return 0 } return m4_f1(n - 1) + 1 }
function m4_f1(n) { if n <= 0 { return 0 } return m4_f2(n - 1) + 1 }
function m4_f2(n) { if n <= 0 { return 0 } return m4_f3(n - 1) + 1 }
function m4_f3(n) { if n <= 0 { return 0 } return m4_f0(n - 1) + 1 }

function m5_f0(n) { if n <= 0 { return 0 } return m5_f1(n - 1) + 1 }
function m5_f1(n) { if n <= 0 { return 0 } return m5_f2(n - 1) + 1 }
function m5_f2(n) { if n <= 0 { return 0 } return m5_f3(n - 1) + 1 }
function m5_f3(n) { if n <= 0 { return 0 } return m5_f4(n - 1) + 1 }
function m5_f4(n) { if n <= 0 { return 0 } return m5_f0(n - 1) + 1 }

function m10_f0(n) { if n <= 0 { return 0 } return m10_f1(n - 1) + 1 }
function m10_f1(n) { if n <= 0 { return 0 } return m10_f2(n - 1) + 1 }
function m10_f2(n) { if n <= 0 { return 0 } return m10_f3(n - 1) + 1 }
function m10_f3(n) { if n <= 0 { return 0 } return m10_f4(n - 1) + 1 }
function m10_f4(n) { if n <= 0 { return 0 } return m10_f5(n - 1) + 1 }
function m10_f5(n) { if n <= 0 { return 0 } return m10_f6(n - 1) + 1 }
function m10_f6(n) { if n <= 0 { return 0 } return m10_f7(n - 1) + 1 }
function m10_f7(n) { if n <= 0 { return 0 } return m10_f8(n - 1) + 1 }
function m10_f8(n) { if n <= 0 { return 0 } return m10_f9(n - 1) + 1 }
function m10_f9(n) { if n <= 0 { return 0 } return m10_f0(n - 1) + 1 }

r2 = 0 : int
i = 0 : int
while i < 5000 {
  r2 = r2 + m2_f0(20)
  i = i + 1
}

r3 = 0 : int
i = 0 : int
while i < 3333 {
  r3 = r3 + m3_f0(20)
  i = i + 1
}

r4 = 0 : int
i = 0 : int
while i < 2500 {
  r4 = r4 + m4_f0(20)
  i = i + 1
}

r5 = 0 : int
i = 0 : int
while i < 2000 {
  r5 = r5 + m5_f0(20)
  i = i + 1
}

r10 = 0 : int
i = 0 : int
while i < 1000 {
  r10 = r10 + m10_f0(20)
  i = i + 1
}

<: %"{r2}{r3}{r4}{r5}{r10}"
