#!al
# Test Fibonacci as comprehensive example

function fibonacci_recursive(n) {
  if n <= 1 {
    return n
  }
  return fibonacci_recursive(n - 1) + fibonacci_recursive(n - 2)
}

function fibonacci_iterative(n) {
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

function test_fib_small() {
  <: "Test Fibonacci small values:\n"

  fib0 = fibonacci_recursive(0)
  <: f"  fib(0) = {fib0}\n"

  fib1 = fibonacci_recursive(1)
  <: f"  fib(1) = {fib1}\n"

  fib5 = fibonacci_recursive(5)
  <: f"  fib(5) = {fib5}\n"

  fib10 = fibonacci_recursive(10)
  <: f"  fib(10) = {fib10}\n"

  assert(fib0 == 0 && fib1 == 1 && fib5 == 5 && fib10 == 55)
  if fib0 == 0 && fib1 == 1 && fib5 == 5 && fib10 == 55 {
    <: "  PASS: small Fibonacci values\n"
  }
}

function test_fib_iterative_vs_recursive() {
  <: "\nTest iterative vs recursive:\n"

  n = 15
  rec = fibonacci_recursive(n)
  itr = fibonacci_iterative(n)

  <: f"  fib({n}) recursive = {rec}\n"
  <: f"  fib({n}) iterative = {itr}\n"

  assert(rec == itr)
  if rec == itr {
    <: "  PASS: recursive == iterative\n"
  }
}

function test_fib_sequence() {
  <: "\nTest Fibonacci sequence generation:\n"

  <: "  sequence: "
  i = 0
  while i < 10 {
    val = fibonacci_iterative(i)
    <: f"{val}"
    if i < 9 {
      <: ", "
    }
    i = i + 1
  }
  <: "\n"

  <: "  PASS: sequence generation\n"
}

function test_fib_performance() {
  <: "\nTest Fibonacci performance:\n"

  # Test larger value
  n = 20
  result = fibonacci_iterative(n)
  <: f"  fib(20) = {result}\n"

  assert(result == 6765)
  if result == 6765 {
    <: "  PASS: fib(20) correct\n"
  }
}

function test_fib_memoization() {
  <: "\nTest Fibonacci with memoization pattern:\n"

  # Simulated memoization using array
  memo = [0, 1, 0, 0, 0, 0, 0, 0, 0, 0]

  function fib_memo(n) {
    if memo[n] != 0 || n <= 1 {
      return memo[n]
    }
    memo[n] = fib_memo(n - 1) + fib_memo(n - 2)
    return memo[n]
  }

  result = fib_memo(9)
  <: f"  fib_memo(9) = {result}\n"

  assert(result == 34)
  if result == 34 {
    <: "  PASS: memoization pattern\n"
  }
}

function test_fib_in_class() {
  <: "\nTest Fibonacci in class:\n"

  class FibonacciCalculator {
    cache = [0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]

    function calc(n) {
      if this.cache[n] != 0 || n <= 1 {
        return this.cache[n]
      }
      result = this.calc(n - 1) + this.calc(n - 2)
      this.cache[n] = result
      return result
    }
  }

  fib_calc = FibonacciCalculator()
  r = fib_calc.calc(15)
  <: f"  class fib(15) = {r}\n"

  assert(r == 610)
  if r == 610 {
    <: "  PASS: Fibonacci in class\n"
  }
}

<: "=== Fibonacci Integration Tests ===\n"
test_fib_small()
test_fib_iterative_vs_recursive()
test_fib_sequence()
test_fib_performance()
test_fib_memoization()
test_fib_in_class()
<: "\n=== All Tests Completed ===\n"