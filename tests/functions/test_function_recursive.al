#!al
# Test recursive function calls

function TestBasicRecursion() {
  <: "Test basic recursion (factorial):\n"

  function factorial(n) {
    if n <= 1 {
      return 1
    }
    return n * factorial(n - 1)
  }

  <: %"  factorial(1) = {factorial(1)}\n"
  <: %"  factorial(5) = {factorial(5)}\n"
  <: %"  factorial(10) = {factorial(10)}\n"

  assert(factorial(5) == 120 && factorial(10) == 3628800)
  if factorial(5) == 120 && factorial(10) == 3628800 {
    <: "  PASS: basic recursion\n"
  }
}

function TestFibonacci() {
  <: "\nTest Fibonacci recursion:\n"

  function fib(n) {
    if n <= 1 {
      return n
    }
    return fib(n - 1) + fib(n - 2)
  }

  <: %"  fib(0) = {fib(0)}\n"
  <: %"  fib(1) = {fib(1)}\n"
  <: %"  fib(10) = {fib(10)}\n"

  assert(fib(10) == 55)
  if fib(10) == 55 {
    <: "  PASS: Fibonacci recursion\n"
  }
}

function TestRecursiveSum() {
  <: "\nTest recursive sum:\n"

  function SumToN(n) {
    if n == 0 {
      return 0
    }
    return n + SumToN(n - 1)
  }

  <: %"  sum_to_n(10) = {SumToN(10)}\n"
  <: %"  sum_to_n(100) = {SumToN(100)}\n"

  assert(SumToN(10) == 55 && SumToN(100) == 5050)
  if SumToN(10) == 55 && SumToN(100) == 5050 {
    <: "  PASS: recursive sum\n"
  }
}

function TestRecursiveGcd() {
  <: "\nTest recursive GCD:\n"

  function gcd(a, b) {
    if b == 0 {
      return a
    }
    return gcd(b, a % b)
  }

  <: %"  gcd(48, 18) = {gcd(48, 18)}\n"
  <: %"  gcd(100, 35) = {gcd(100, 35)}\n"

  assert(gcd(48, 18) == 6 && gcd(100, 35) == 5)
  if gcd(48, 18) == 6 && gcd(100, 35) == 5 {
    <: "  PASS: recursive GCD\n"
  }
}

# Mutual recursion: mutually recursive functions must be defined at module
# scope (or pass each other as parameters) - two nested functions capturing
# each other's bindings form a closure ring that rc reclamation can never
# free, and the compiler rejects that shape.
function IsEven(n) {
  if n == 0 {
    return true
  }
  return IsOdd(n - 1)
}

function IsOdd(n) {
  if n == 0 {
    return false
  }
  return IsEven(n - 1)
}

function TestMutualRecursion() {
  <: "\nTest mutual recursion:\n"

  <: %"  is_even(0) = {IsEven(0)}\n"
  <: %"  is_even(4) = {IsEven(4)}\n"
  <: %"  is_even(7) = {IsEven(7)}\n"
  <: %"  is_odd(5) = {IsOdd(5)}\n"

  assert(IsEven(4) && not IsEven(7) && IsOdd(5))
  if IsEven(4) && not IsEven(7) && IsOdd(5) {
    <: "  PASS: mutual recursion\n"
  }
}

function TestTailRecursivePattern() {
  <: "\nTest tail-recursive pattern:\n"

  function SumTail(n, accumulator) {
    if n == 0 {
      return accumulator
    }
    return SumTail(n - 1, accumulator + n)
  }

  <: %"  sum_tail(10, 0) = {SumTail(10, 0)}\n"

  assert(SumTail(10, 0) == 55)
  if SumTail(10, 0) == 55 {
    <: "  PASS: tail-recursive pattern\n"
  }
}

function TestRecursiveArraySum() {
  <: "\nTest recursive array sum:\n"

  function ArraySum(arr, index) {
    if index >= arr.len {
      return 0
    }
    return arr[index] + ArraySum(arr, index + 1)
  }

  nums = [1, 2, 3, 4, 5]
  <: %"  array_sum(nums, 0) = {ArraySum(nums, 0)}\n"

  assert(ArraySum(nums, 0) == 15)
  if ArraySum(nums, 0) == 15 {
    <: "  PASS: recursive array sum\n"
  }
}

function TestRecursiveDepth() {
  <: "\nTest recursion depth (limited):\n"

  function DepthCounter(n) {
    if n == 0 {
      return 0
    }
    return 1 + DepthCounter(n - 1)
  }

  <: %"  depth_counter(20) = {DepthCounter(20)}\n"

  assert(DepthCounter(20) == 20)
  if DepthCounter(20) == 20 {
    <: "  PASS: recursion depth 20\n"
  }
}

<: "=== Recursive Function Tests ===\n"
TestBasicRecursion()
TestFibonacci()
TestRecursiveSum()
TestRecursiveGcd()
TestMutualRecursion()
TestTailRecursivePattern()
TestRecursiveArraySum()
TestRecursiveDepth()
<: "\n=== All Tests Completed ===\n"