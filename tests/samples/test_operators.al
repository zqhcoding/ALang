#!al
# Test: Arithmetic and comparison operators

# Arithmetic
a = 10
b = 3

print(a + b)  # 13
print(a - b)  # 7
print(a * b)  # 30
print(a / b)  # 3.33...

# Comparison
print(a > b)   # true
print(a < b)   # false
print(a >= b)  # true
print(a <= b)  # false
print(a == b)  # false
print(a != b)  # true

# Logical
x = true
y = false
print(x || y)  # true
print(x && y)  # false

# Augmented assignment
val = 10
val += 5
print(val)  # 15

val -= 3
print(val)  # 12

val *= 2
print(val)  # 24

val /= 4
print(val)  # 6