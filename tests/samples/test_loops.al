#!alang
# Test: Comprehensive loop patterns

# Simple countdown
function countdown(n) {
  print("Countdown:")
  while n > 0 {
    print(n)
    n = n - 1
  }
  print("Done!")
}

# Sum from 1 to n
function sum_to_n(n) {
  total = 0
  i = 1
  while i <= n {
    total = total + i
    i = i + 1
  }
  return total
}

# Multiplication table
function multiply_table(num) {
  print("Table for:")
  print(num)
  i = 1
  while i <= 5 {
    result = num * i
    print(result)
    i = i + 1
  }
}

# Nested loops - pattern
function pattern(rows) {
  print("Pattern:")
  r = 1
  while r <= rows {
    c = 1
    while c <= r {
      print("*")
      c = c + 1
    }
    r = r + 1
  }
}

# Main tests
countdown(3)

print("Sum 1 to 10:")
s = sum_to_n(10)
print(s)

multiply_table(7)

print("Pattern 4:")
pattern(4)

print("All loop tests done!")