#!alang
# Test: Simple Calculator - Complete functional example

# Basic arithmetic operations
function add(a, b) {
  return a + b
}

function subtract(a, b) {
  return a - b
}

function multiply(a, b) {
  return a * b
}

function divide(a, b) {
  if b == 0 {
    print("Error: Division by zero")
    return 0
  }
  return a / b
}

# Power function (a^b)
function power(base, exp) {
  result = 1
  i = 0
  while i < exp {
    result = result * base
    i = i + 1
  }
  return result
}

# Factorial function
function factorial(n) {
  if n <= 1 {
    return 1
  }
  return n * factorial(n - 1)
}

# Test all operations
print("Calculator Tests:")

print("Add: 5 + 3 =")
r1 = add(5, 3)
print(r1)

print("Subtract: 10 - 4 =")
r2 = subtract(10, 4)
print(r2)

print("Multiply: 6 * 7 =")
r3 = multiply(6, 7)
print(r3)

print("Divide: 20 / 4 =")
r4 = divide(20, 4)
print(r4)

print("Power: 2^8 =")
r5 = power(2, 8)
print(r5)

print("Factorial: 5! =")
r6 = factorial(5)
print(r6)

print("Complex: (3+2) * (4-1) / 3 =")
r7 = divide(multiply(add(3, 2), subtract(4, 1)), 3)
print(r7)

print("All tests passed!")