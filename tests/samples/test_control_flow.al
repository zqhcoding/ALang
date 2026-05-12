#!al
# Test: Control flow statements

# If-else
function test_if(x) {
  if x > 10 {
    return "big"
  } else {
    return "small"
  }
}

print(test_if(15))
print(test_if(5))

# While loop
function test_while(n) {
  i = 0
  sum = 0
  while i < n {
    sum = sum + i
    i = i + 1
  }
  return sum
}

print(test_while(5))

# For loop with array
function test_for() {
  arr = (10, 20, 30)
  total = 0
  for elem : arr {
    total = total + elem
  }
  return total
}

print(test_for())

# Nested control flow
function test_nested(n) {
  if n > 0 {
    i = 0
    while i < n {
      if i == 2 {
        return i
      }
      i = i + 1
    }
  }
  return 0
}

print(test_nested(5))