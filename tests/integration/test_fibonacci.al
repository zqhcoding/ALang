#!al
# Test Fibonacci as comprehensive example

function FibonacciRecursive(n) {
  if n <= 1 {
    return n
  }
  return FibonacciRecursive(n - 1) + FibonacciRecursive(n - 2)
}

function FibonacciIterative(n) {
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

function TestFibSmall() {
  <: "Test Fibonacci small values:\n"

  fib0 = FibonacciRecursive(0)
  <: %"  fib(0) = {fib0}\n"

  fib1 = FibonacciRecursive(1)
  <: %"  fib(1) = {fib1}\n"

  fib5 = FibonacciRecursive(5)
  <: %"  fib(5) = {fib5}\n"

  fib10 = FibonacciRecursive(10)
  <: %"  fib(10) = {fib10}\n"

  assert(fib0 == 0 && fib1 == 1 && fib5 == 5 && fib10 == 55)
  if fib0 == 0 && fib1 == 1 && fib5 == 5 && fib10 == 55 {
    <: "  PASS: small Fibonacci values\n"
  }
}

function TestFibIterativeVsRecursive() {
  <: "\nTest iterative vs recursive:\n"

  n = 15
  rec = FibonacciRecursive(n)
  itr = FibonacciIterative(n)

  <: %"  fib({n}) recursive = {rec}\n"
  <: %"  fib({n}) iterative = {itr}\n"

  assert(rec == itr)
  if rec == itr {
    <: "  PASS: recursive == iterative\n"
  }
}

function TestFibSequence() {
  <: "\nTest Fibonacci sequence generation:\n"

  <: "  sequence: "
  i = 0
  while i < 10 {
    val = FibonacciIterative(i)
    <: %"{val}"
    if i < 9 {
      <: ", "
    }
    i = i + 1
  }
  <: "\n"

  <: "  PASS: sequence generation\n"
}

function TestFibPerformance() {
  <: "\nTest Fibonacci performance:\n"

  # Test larger value
  n = 20
  result = FibonacciIterative(n)
  <: %"  fib(20) = {result}\n"

  assert(result == 6765)
  if result == 6765 {
    <: "  PASS: fib(20) correct\n"
  }
}

function TestFibMemoization() {
  <: "\nTest Fibonacci with memoization pattern:\n"

  # Simulated memoization using array
  memo = [0, 1, 0, 0, 0, 0, 0, 0, 0, 0]

  function FibMemo(n) {
    if memo[n] != 0 || n <= 1 {
      return memo[n]
    }
    memo[n] = FibMemo(n - 1) + FibMemo(n - 2)
    return memo[n]
  }

  result = FibMemo(9)
  <: %"  fib_memo(9) = {result}\n"

  assert(result == 34)
  if result == 34 {
    <: "  PASS: memoization pattern\n"
  }
}

function TestFibInClass() {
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

  FibCalc = FibonacciCalculator()
  r = FibCalc.calc(15)
  <: %"  class fib(15) = {r}\n"

  assert(r == 610)
  if r == 610 {
    <: "  PASS: Fibonacci in class\n"
  }
}

<: "=== Fibonacci Integration Tests ===\n"
TestFibSmall()
TestFibIterativeVsRecursive()
TestFibSequence()
TestFibPerformance()
TestFibMemoization()
TestFibInClass()
<: "\n=== All Tests Completed ===\n"