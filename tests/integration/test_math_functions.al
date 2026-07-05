#!al
# Test math functions as comprehensive example

function Abs(x) {
  if x < 0 {
    return -x
  }
  return x
}

function TestAbs() {
  <: "Test abs function:\n"

  <: %"  Abs(5) = {Abs(5)}\n"
  <: %"  Abs(-5) = {Abs(-5)}\n"
  <: %"  Abs(0) = {Abs(0)}\n"

  assert(Abs(-5) == 5)
  if Abs(-5) == 5 {
    <: "  PASS: abs function\n"
  }
}

function Sign(x) {
  if x > 0 {
    return 1
  } else if x < 0 {
    return -1
  }
  return 0
}

function TestSign() {
  <: "\nTest sign function:\n"

  <: %"  Sign(10) = {Sign(10)}\n"
  <: %"  Sign(-10) = {Sign(-10)}\n"
  <: %"  Sign(0) = {Sign(0)}\n"

  assert(Sign(10) == 1 && Sign(-10) == -1 && Sign(0) == 0)
  if Sign(10) == 1 && Sign(-10) == -1 && Sign(0) == 0 {
    <: "  PASS: sign function\n"
  }
}

function Gcd(a, b) {
  while b != 0 {
    temp = b
    b = a % b
    a = temp
  }
  return a
}

function TestGcd() {
  <: "\nTest gcd function:\n"

  <: %"  Gcd(12, 8) = {Gcd(12, 8)}\n"
  <: %"  Gcd(15, 10) = {Gcd(15, 10)}\n"
  <: %"  Gcd(100, 25) = {Gcd(100, 25)}\n"

  assert(Gcd(12, 8) == 4 && Gcd(100, 25) == 25)
  if Gcd(12, 8) == 4 && Gcd(100, 25) == 25 {
    <: "  PASS: gcd function\n"
  }
}

function Lcm(a, b) {
  return Abs(a * b) / Gcd(a, b)
}

function TestLcm() {
  <: "\nTest lcm function:\n"

  <: %"  Lcm(4, 6) = {Lcm(4, 6)}\n"
  <: %"  Lcm(3, 5) = {Lcm(3, 5)}\n"

  assert(Lcm(4, 6) == 12)
  if Lcm(4, 6) == 12 {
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

function Factorial(n) {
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

  <: %"  Factorial(0) = {Factorial(0)}\n"
  <: %"  Factorial(1) = {Factorial(1)}\n"
  <: %"  Factorial(5) = {Factorial(5)}\n"
  <: %"  Factorial(10) = {Factorial(10)}\n"

  assert(Factorial(5) == 120 && Factorial(10) == 3628800)
  if Factorial(5) == 120 && Factorial(10) == 3628800 {
    <: "  PASS: factorial function\n"
  }
}

function Power(base, exp) {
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

  <: %"  Power(2, 3) = {Power(2, 3)}\n"
  <: %"  Power(5, 4) = {Power(5, 4)}\n"

  assert(Power(2, 3) == 8 && Power(5, 4) == 625)
  if Power(2, 3) == 8 && Power(5, 4) == 625 {
    <: "  PASS: power function\n"
  }
}

function Fibonacci(n) {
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

  <: %"  fib(0) = {Fibonacci(0)}\n"
  <: %"  fib(1) = {Fibonacci(1)}\n"
  <: %"  fib(10) = {Fibonacci(10)}\n"

  assert(Fibonacci(10) == 55)
  if Fibonacci(10) == 55 {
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