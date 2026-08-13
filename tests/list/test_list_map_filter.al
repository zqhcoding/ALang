# Test: map, filter, reduce on lists
# Covers: basic usage, closures, chaining, reduce with initial value

# ===== map =====
function Double(x) {
  return x * 2
}
lst1 = [1, 2, 3]
result1 = lst1.map(Double)
<: result1.len    # 3
<: result1[0]     # 2
<: result1[1]     # 4
<: result1[2]     # 6

# ===== filter =====
function IsEven(x) {
  return x % 2 == 0
}
lst2 = [1, 2, 3, 4]
result2 = lst2.filter(IsEven)
<: result2.len    # 2
<: result2[0]     # 2
<: result2[1]     # 4

# ===== reduce =====
function Add(a, b) {
  return a + b
}
lst3 = [1, 2, 3]
<: lst3.reduce(Add)      # 6
<: lst3.reduce(Add, 10)  # 16

# ===== chaining =====
lst4 = [1, 2, 3, 4, 5]
result3 = lst4.filter(IsEven).map(Double)
<: result3.len    # 2
<: result3[0]     # 4
<: result3[1]     # 8