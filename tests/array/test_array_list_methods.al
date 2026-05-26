# Test: List/Array methods
# Covers: append, push, pop, pop(i), insert, remove, contains, index, count,
#         sort, reverse, clear, first, last, empty, min, max, sum, join,
#         slice, flatten, unique, map, filter, reduce, negative subscript

# ===== append / push =====
a1 = [1, 2, 3]
a1.append(4)
<: a1.len     # 4
<: a1[3]      # 4

a2 = [10]
a2.push(20)
a2.push(30)
<: a2.len     # 3
<: a2[2]      # 30

# ===== pop =====
a3 = [10, 20, 30]
x = a3.pop()
<: x          # 30
<: a3.len     # 2

a4 = [10, 20, 30]
y = a4.pop(1)
<: y          # 20
<: a4.len     # 2
<: a4[1]      # 30

# ===== insert =====
a5 = [10, 30, 40]
a5.insert(1, 20)
<: a5.len     # 4
<: a5[1]      # 20

# ===== remove =====
a6 = [1, 2, 3, 2, 4]
a6.remove(2)
<: a6.len     # 4
<: a6[1]      # 3

# ===== contains =====
a7 = [10, 20, 30]
<: a7.contains(20)   # true
<: a7.contains(99)   # false

# ===== index =====
a8 = [10, 20, 30, 20]
<: a8.index(20)      # 1
<: a8.index(99)      # -1

# ===== count =====
a9 = [1, 2, 3, 2, 2]
<: a9.count(2)       # 3
<: a9.count(1)       # 1
<: a9.count(99)      # 0

# ===== sort =====
a10 = [3, 1, 4, 1, 5]
a10.sort()
<: a10[0]    # 1
<: a10[1]    # 1
<: a10[2]    # 3
<: a10[3]    # 4
<: a10[4]    # 5

a11 = [30, 10, 20]
a11.sort()
<: a11[0]    # 10
<: a11[1]    # 20
<: a11[2]    # 30

# ===== reverse =====
a12 = [1, 2, 3]
a12.reverse()
<: a12[0]    # 3
<: a12[1]    # 2
<: a12[2]    # 1

# ===== clear =====
a13 = [1, 2, 3]
a13.clear()
<: a13.len     # 0
<: a13.empty() # true

# ===== first / last =====
a14 = [10, 20, 30]
<: a14.first()  # 10
<: a14.last()   # 30

# ===== empty =====
a15 = []
<: a15.empty()  # true

a16 = [1]
<: a16.empty()  # false

# ===== min / max =====
a17 = [3, 1, 4, 1, 5, 9]
<: a17.min()    # 1
<: a17.max()    # 9

a18 = [10, 20, 30]
<: a18.min()    # 10
<: a18.max()    # 30

# ===== sum =====
a19 = [1, 2, 3, 4, 5]
<: a19.sum()    # 15

a20 = [1.5, 2.5]
<: a20.sum()    # 4.0

# ===== join =====
a21 = ["hello", "world"]
<: a21.join(" ")   # "hello world"

a22 = ["a", "b", "c"]
<: a22.join(",")   # "a,b,c"

a23 = [1, 2, 3]
<: a23.join("-")   # "1-2-3"

# ===== slice (method) =====
a24 = [0, 1, 2, 3, 4, 5]
r1 = a24.slice(1, 4)
<: r1[0]     # 1
<: r1[1]     # 2
<: r1[2]     # 3
<: r1.len    # 3

r2 = a24.slice(3)
<: r2[0]     # 3
<: r2.len    # 3

# ===== slice with step (method) =====
r3 = a24.slice(0, 6, 2)
<: r3[0]     # 0
<: r3[1]     # 2
<: r3[2]     # 4
<: r3.len    # 3

# Reverse slice: slice(5, 0, -1) = elements from 5 down to (not including) 0 = [5,4,3,2,1]
r4 = a24.slice(5, 0, -1)
<: r4[0]     # 5
<: r4[1]     # 4
<: r4.len    # 5

# Full reverse via bracket syntax: arr[::-1]
r4b = a24[::-1]
<: r4b[0]    # 5
<: r4b.len   # 6

# ===== slice (bracket syntax with step) =====
a25 = [0, 1, 2, 3, 4, 5]
<: a25[::2].len   # 3
<: a25[1::2].len  # 3
<: a25[::-1].len  # 6

# ===== flatten =====
a26 = [[1, 2], [3, 4], [5]]
r5 = a26.flatten()
<: r5.len    # 5
<: r5[0]     # 1
<: r5[4]     # 5

a27 = [1, [2, 3], 4]
r6 = a27.flatten()
<: r6.len    # 4
<: r6[0]     # 1
<: r6[3]     # 4

# ===== unique =====
a28 = [1, 2, 2, 3, 3, 4]
r7 = a28.unique()
<: r7.len    # 4
<: r7[0]     # 1
<: r7[1]     # 2
<: r7[2]     # 3
<: r7[3]     # 4

a29 = [1, 1, 1]
r8 = a29.unique()
<: r8.len    # 1
<: r8[0]     # 1

# ===== negative subscript =====
a30 = [10, 20, 30, 40, 50]
<: a30[-1]   # 50
<: a30[-2]   # 40
<: a30[-5]   # 10

a30[-1] = 99
<: a30[4]    # 99

# ===== chaining =====
a31 = [3, 1, 2]
a31.sort().reverse()
<: a31[0]    # 3
<: a31[1]    # 2
<: a31[2]    # 1

a32 = [1]
a32.append(2).append(3)
<: a32.len   # 3
<: a32[2]    # 3

# ===== mixed type operations =====
a33 = [1, 2.5, 3]
<: a33.sum()     # 6.5

a34 = ["x", "y", "z"]
<: a34.join("")   # "xyz"

a35 = [1, 2, 3]
<: a35.contains(2)   # true
<: a35.index(3)      # 2

# ===== map =====
function double(x) {
  return x * 2
}
a36 = [1, 2, 3, 4, 5]
r9 = a36.map(double)
<: r9.len     # 5
<: r9[0]      # 2
<: r9[1]      # 4
<: r9[4]      # 10

function square(x) {
  return x * x
}
a37 = [1, 2, 3]
r10 = a37.map(square)
<: r10[0]     # 1
<: r10[1]     # 4
<: r10[2]     # 9

# ===== filter =====
function isEven(x) {
  return x % 2 == 0
}
a38 = [1, 2, 3, 4, 5, 6]
r11 = a38.filter(isEven)
<: r11.len    # 3
<: r11[0]     # 2
<: r11[1]     # 4
<: r11[2]     # 6

function isPositive(x) {
  return x > 0
}
a39 = [-1, 2, -3, 4, 5]
r12 = a39.filter(isPositive)
<: r12.len    # 3
<: r12[0]     # 2
<: r12[1]     # 4
<: r12[2]     # 5

# ===== reduce =====
function add(a, b) {
  return a + b
}
a40 = [1, 2, 3, 4, 5]
<: a40.reduce(add)      # 15

a41 = [1, 2, 3]
<: a41.reduce(add, 10)  # 16

function multiply(a, b) {
  return a * b
}
a42 = [1, 2, 3, 4]
<: a42.reduce(multiply, 1)  # 24

# ===== map/filter chaining =====
a43 = [-1, 2, -3, 4, 5]
r13 = a43.filter(isPositive).map(double)
<: r13.len    # 3
<: r13[0]     # 4
<: r13[1]     # 8
<: r13[2]     # 10