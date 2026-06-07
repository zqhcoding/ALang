#!al
# Complete Example: Prime Number Analysis Tool
# Demonstrates: functions, recursion, loops, conditions, mathematical operations

# Check if a number is prime
function IsPrime(n) {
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
function CountPrimes(limit) {
  count = 0
  i = 2
  while i <= limit {
    if IsPrime(i) == 1 {
      count = count + 1
    }
    i = i + 1
  }
  return count
}

# Find nth prime number
function NthPrime(n) {
  count = 0
  candidate = 2
  while count < n {
    if IsPrime(candidate) == 1 {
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
function SumPrimes(n) {
  total = 0
  count = 0
  candidate = 2
  while count < n {
    if IsPrime(candidate) == 1 {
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
result1 = IsPrime(17)
print("is_prime(17):")
print(result1)

result2 = IsPrime(18)
print("is_prime(18):")
print(result2)

print("")
print("=== Prime Statistics ===")

# Count primes in ranges
print("Primes up to 10:")
c1 = CountPrimes(10)
print(c1)

print("Primes up to 50:")
c2 = CountPrimes(50)
print(c2)

print("Primes up to 100:")
c3 = CountPrimes(100)
print(c3)

print("")
print("=== Finding Prime Numbers ===")

# Find specific primes
print("1st prime:")
p1 = NthPrime(1)
print(p1)

print("5th prime:")
p2 = NthPrime(5)
print(p2)

print("10th prime:")
p3 = NthPrime(10)
print(p3)

print("")
print("=== Prime Summations ===")

# Sum primes
print("Sum of first 5 primes:")
s1 = SumPrimes(5)
print(s1)

print("Sum of first 10 primes:")
s2 = SumPrimes(10)
print(s2)

print("")
print("=== Analysis Complete ===")
print("Tool executed successfully!")