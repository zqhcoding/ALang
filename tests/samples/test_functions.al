#!al
# Test: Function definitions and calls

# Simple function
function add(a, b) {
  return a + b
}

# Function with default parameter
function greet(name = "World") {
  return "Hello, " + name
}

# Nested function calls
function multiply(x, y) {
  return x * y
}

# Main
result1 = add(3, 5)
print(result1)

result2 = multiply(2, 4)
print(result2)

result3 = add(multiply(2, 3), 4)
print(result3)