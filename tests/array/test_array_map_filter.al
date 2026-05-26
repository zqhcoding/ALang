# Test: map, filter, reduce on arrays
# Covers: basic usage, closures, chaining, reduce with initial value

# ===== map =====
function double(x) {
  return x * 2
}
arr1 = [1, 2, 3]
result1 = arr1.map(double)
<: result1.len    # 3
<: result1[0]     # 2
<: result1[1]     # 4
<: result1[2]     # 6

# ===== filter =====
function isEven(x) {
  return x % 2 == 0
}
arr2 = [1, 2, 3, 4]
result2 = arr2.filter(isEven)
<: result2.len    # 2
<: result2[0]     # 2
<: result2[1]     # 4

# ===== reduce =====
function add(a, b) {
  return a + b
}
arr3 = [1, 2, 3]
<: arr3.reduce(add)      # 6
<: arr3.reduce(add, 10)  # 16

# ===== chaining =====
arr4 = [1, 2, 3, 4, 5]
result3 = arr4.filter(isEven).map(double)
<: result3.len    # 2
<: result3[0]     # 4
<: result3[1]     # 8