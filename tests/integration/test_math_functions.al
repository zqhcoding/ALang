#!al
# Test math functions as comprehensive example

function abs(x) {
  if x < 0 {
    return -x
  }
  return x
}

function TestAbs() {
  <: "Test abs function:\n"

  <: %"  abs(5) = {abs(5)}\n"
  <: %"  abs(-5) = {abs(-5)}\n"
  <: %"  abs(0) = {abs(0)}\n"

  assert(abs(-5) == 5)
  if abs(-5) == 5 {
    <: "  PASS: abs function\n"
  }
}

function sign(x) {
  if x > 0 {
    return 1
  } else if x < 0 {
    return -1
  }
  return 0
}

function TestSign() {
  <: "\nTest sign function:\n"

  <: %"  sign(10) = {sign(10)}\n"
  <: %"  sign(-10) = {sign(-10)}\n"
  <: %"  sign(0) = {sign(0)}\n"

  assert(sign(10) == 1 && sign(-10) == -1 && sign(0) == 0)
  if sign(10) == 1 && sign(-10) == -1 && sign(0) == 0 {
    <: "  PASS: sign function\n"
  }
}

function gcd(a, b) {
  while b != 0 {
    temp = b
    b = a % b
    a = temp
  }
  return a
}

function TestGcd() {
  <: "\nTest gcd function:\n"

  <: %"  gcd(12, 8) = {gcd(12, 8)}\n"
  <: %"  gcd(15, 10) = {gcd(15, 10)}\n"
  <: %"  gcd(100, 25) = {gcd(100, 25)}\n"

  assert(gcd(12, 8) == 4 && gcd(100, 25) == 25)
  if gcd(12, 8) == 4 && gcd(100, 25) == 25 {
    <: "  PASS: gcd function\n"
  }
}

function lcm(a, b) {
  return abs(a * b) / gcd(a, b)
}

function TestLcm() {
  <: "\nTest lcm function:\n"

  <: %"  lcm(4, 6) = {lcm(4, 6)}\n"
  <: %"  lcm(3, 5) = {lcm(3, 5)}\n"

  assert(lcm(4, 6) == 12)
  if lcm(4, 6) == 12 {
    <: "  PASS: lcm function\n"
  }
}

function IsPrime(n) {
  if n < 2 {
    return false
  }
  if n == 2 {
    return true
  }
  if n % 2 == 0 {
    return false
  }

  i = 3
  while i * i <= n {
    if n % i == 0 {
      return false
    }
    i = i + 2
  }
  return true
}

function TestIsPrime() {
  <: "\nTest is_prime function:\n"

  <: %"  is_prime(2) = {IsPrime(2)}\n"
  <: %"  is_prime(17) = {IsPrime(17)}\n"
  <: %"  is_prime(18) = {IsPrime(18)}\n"
  <: %"  is_prime(97) = {IsPrime(97)}\n"

  assert(IsPrime(17) && not IsPrime(18))
  if IsPrime(17) && not IsPrime(18) {
    <: "  PASS: is_prime function\n"
  }
}

function factorial(n) {
  if n <= 1 {
    return 1
  }
  result = 1
  i = 2
  while i <= n {
    result = result * i
    i = i + 1
  }
  return result
}

function TestFactorial() {
  <: "\nTest factorial function:\n"

  <: %"  factorial(0) = {factorial(0)}\n"
  <: %"  factorial(1) = {factorial(1)}\n"
  <: %"  factorial(5) = {factorial(5)}\n"
  <: %"  factorial(10) = {factorial(10)}\n"

  assert(factorial(5) == 120 && factorial(10) == 3628800)
  if factorial(5) == 120 && factorial(10) == 3628800 {
    <: "  PASS: factorial function\n"
  }
}

function power(base, exp) {
  result = 1
  i = 0
  while i < exp {
    result = result * base
    i = i + 1
  }
  return result
}

function TestPower() {
  <: "\nTest power function:\n"

  <: %"  power(2, 3) = {power(2, 3)}\n"
  <: %"  power(5, 4) = {power(5, 4)}\n"

  assert(power(2, 3) == 8 && power(5, 4) == 625)
  if power(2, 3) == 8 && power(5, 4) == 625 {
    <: "  PASS: power function\n"
  }
}

function fibonacci(n) {
  if n <= 1 {
    return n
  }
  a = 0
  b = 1
  i = 2
  while i <= n {
    temp = a + b
    a = b
    b = temp
    i = i + 1
  }
  return b
}

function TestFibonacci() {
  <: "\nTest fibonacci function:\n"

  <: %"  fib(0) = {fibonacci(0)}\n"
  <: %"  fib(1) = {fibonacci(1)}\n"
  <: %"  fib(10) = {fibonacci(10)}\n"

  assert(fibonacci(10) == 55)
  if fibonacci(10) == 55 {
    <: "  PASS: fibonacci function\n"
  }
}

<: "=== Math Functions Integration Tests ===\n"
TestAbs()
TestSign()
TestGcd()
TestLcm()
TestIsPrime()
TestFactorial()
TestPower()
TestFibonacci()
<: "\n=== All Tests Completed ===\n"