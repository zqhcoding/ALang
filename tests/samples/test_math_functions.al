#!alang
# Test: Mathematical functions - A complete math library

# Absolute value
function abs(x) {
  if x < 0 {
    return 0 - x
  }
  return x
}

# Square root approximation (Newton's method)
function sqrt_approx(n) {
  if n <= 0 {
    return 0
  }
  x = n
  # Iterate 10 times for approximation
  i = 0
  while i < 10 {
    x = (x + n / x) / 2
    i = i + 1
  }
  return x
}

# Greatest common divisor
function gcd(a, b) {
  while b != 0 {
    temp = b
    b = a % b
    a = temp
  }
  return a
}

# Least common multiple
function lcm(a, b) {
  g = gcd(a, b)
  return (a / g) * b
}

# Is prime check
function is_prime(n) {
  if n <= 1 {
    return 0
  }
  if n <= 3 {
    return 1
  }
  if n % 2 == 0 {
    return 0
  }
  i = 3
  while i * i <= n {
    if n % i == 0 {
      return 0
    }
    i = i + 2
  }
  return 1
}

# Sum of squares
function sum_of_squares(n) {
  total = 0
  i = 1
  while i <= n {
    total = total + i * i
    i = i + 1
  }
  return total
}

# Test all functions
print("Math Function Tests:")

neg_five = 0 - 5
print("abs(neg_five) =")
r1 = abs(neg_five)
print(r1)

print("sqrt_approx(16) =")
r2 = sqrt_approx(16)
print(r2)

print("gcd(48, 18) =")
r3 = gcd(48, 18)
print(r3)

print("lcm(4, 6) =")
r4 = lcm(4, 6)
print(r4)

print("is_prime(17) =")
r5 = is_prime(17)
print(r5)

print("sum_of_squares(5) =")
r6 = sum_of_squares(5)
print(r6)

print("All math tests complete!")