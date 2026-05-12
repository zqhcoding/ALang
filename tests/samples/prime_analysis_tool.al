#!alang
# Complete Example: Prime Number Analysis Tool
# Demonstrates: functions, recursion, loops, conditions, mathematical operations

# Check if a number is prime
function is_prime(n) {
  if n <= 1 {
    return 0
  }
  if n == 2 {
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

# Count primes up to n
function count_primes(limit) {
  count = 0
  i = 2
  while i <= limit {
    if is_prime(i) == 1 {
      count = count + 1
    }
    i = i + 1
  }
  return count
}

# Find nth prime number
function nth_prime(n) {
  count = 0
  candidate = 2
  while count < n {
    if is_prime(candidate) == 1 {
      count = count + 1
      if count == n {
        return candidate
      }
    }
    candidate = candidate + 1
  }
  return candidate
}

# Sum of first n primes
function sum_primes(n) {
  total = 0
  count = 0
  candidate = 2
  while count < n {
    if is_prime(candidate) == 1 {
      total = total + candidate
      count = count + 1
    }
    candidate = candidate + 1
  }
  return total
}

# Main analysis
print("=== Prime Number Analysis Tool ===")
print("")

# Test prime check
print("Prime check test:")
result1 = is_prime(17)
print("is_prime(17):")
print(result1)

result2 = is_prime(18)
print("is_prime(18):")
print(result2)

print("")
print("=== Prime Statistics ===")

# Count primes in ranges
print("Primes up to 10:")
c1 = count_primes(10)
print(c1)

print("Primes up to 50:")
c2 = count_primes(50)
print(c2)

print("Primes up to 100:")
c3 = count_primes(100)
print(c3)

print("")
print("=== Finding Prime Numbers ===")

# Find specific primes
print("1st prime:")
p1 = nth_prime(1)
print(p1)

print("5th prime:")
p2 = nth_prime(5)
print(p2)

print("10th prime:")
p3 = nth_prime(10)
print(p3)

print("")
print("=== Prime Summations ===")

# Sum primes
print("Sum of first 5 primes:")
s1 = sum_primes(5)
print(s1)

print("Sum of first 10 primes:")
s2 = sum_primes(10)
print(s2)

print("")
print("=== Analysis Complete ===")
print("Tool executed successfully!")