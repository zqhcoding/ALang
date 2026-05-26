#!al
# Test recursive function calls

function test_basic_recursion() {
  <: "Test basic recursion (factorial):\n"

  function factorial(n) {
    if n <= 1 {
      return 1
    }
    return n * factorial(n - 1)
  }

  <: f"  factorial(1) = {factorial(1)}\n"
  <: f"  factorial(5) = {factorial(5)}\n"
  <: f"  factorial(10) = {factorial(10)}\n"

  assert(factorial(5) == 120 && factorial(10) == 3628800)
  if factorial(5) == 120 && factorial(10) == 3628800 {
    <: "  PASS: basic recursion\n"
  }
}

function test_fibonacci() {
  <: "\nTest Fibonacci recursion:\n"

  function fib(n) {
    if n <= 1 {
      return n
    }
    return fib(n - 1) + fib(n - 2)
  }

  <: f"  fib(0) = {fib(0)}\n"
  <: f"  fib(1) = {fib(1)}\n"
  <: f"  fib(10) = {fib(10)}\n"

  assert(fib(10) == 55)
  if fib(10) == 55 {
    <: "  PASS: Fibonacci recursion\n"
  }
}

function test_recursive_sum() {
  <: "\nTest recursive sum:\n"

  function sum_to_n(n) {
    if n == 0 {
      return 0
    }
    return n + sum_to_n(n - 1)
  }

  <: f"  sum_to_n(10) = {sum_to_n(10)}\n"
  <: f"  sum_to_n(100) = {sum_to_n(100)}\n"

  assert(sum_to_n(10) == 55 && sum_to_n(100) == 5050)
  if sum_to_n(10) == 55 && sum_to_n(100) == 5050 {
    <: "  PASS: recursive sum\n"
  }
}

function test_recursive_gcd() {
  <: "\nTest recursive GCD:\n"

  function gcd(a, b) {
    if b == 0 {
      return a
    }
    return gcd(b, a % b)
  }

  <: f"  gcd(48, 18) = {gcd(48, 18)}\n"
  <: f"  gcd(100, 35) = {gcd(100, 35)}\n"

  assert(gcd(48, 18) == 6 && gcd(100, 35) == 5)
  if gcd(48, 18) == 6 && gcd(100, 35) == 5 {
    <: "  PASS: recursive GCD\n"
  }
}

function test_mutual_recursion() {
  <: "\nTest mutual recursion:\n"

  function is_even(n) {
    if n == 0 {
      return true
    }
    return is_odd(n - 1)
  }

  function is_odd(n) {
    if n == 0 {
      return false
    }
    return is_even(n - 1)
  }

  <: f"  is_even(0) = {is_even(0)}\n"
  <: f"  is_even(4) = {is_even(4)}\n"
  <: f"  is_even(7) = {is_even(7)}\n"
  <: f"  is_odd(5) = {is_odd(5)}\n"

  assert(is_even(4) && not is_even(7) && is_odd(5))
  if is_even(4) && not is_even(7) && is_odd(5) {
    <: "  PASS: mutual recursion\n"
  }
}

function test_tail_recursive_pattern() {
  <: "\nTest tail-recursive pattern:\n"

  function sum_tail(n, accumulator) {
    if n == 0 {
      return accumulator
    }
    return sum_tail(n - 1, accumulator + n)
  }

  <: f"  sum_tail(10, 0) = {sum_tail(10, 0)}\n"

  assert(sum_tail(10, 0) == 55)
  if sum_tail(10, 0) == 55 {
    <: "  PASS: tail-recursive pattern\n"
  }
}

function test_recursive_array_sum() {
  <: "\nTest recursive array sum:\n"

  function array_sum(arr, index) {
    if index >= arr.len {
      return 0
    }
    return arr[index] + array_sum(arr, index + 1)
  }

  nums = [1, 2, 3, 4, 5]
  <: f"  array_sum(nums, 0) = {array_sum(nums, 0)}\n"

  assert(array_sum(nums, 0) == 15)
  if array_sum(nums, 0) == 15 {
    <: "  PASS: recursive array sum\n"
  }
}

function test_recursive_depth() {
  <: "\nTest recursion depth (limited):\n"

  function depth_counter(n) {
    if n == 0 {
      return 0
    }
    return 1 + depth_counter(n - 1)
  }

  <: f"  depth_counter(20) = {depth_counter(20)}\n"

  assert(depth_counter(20) == 20)
  if depth_counter(20) == 20 {
    <: "  PASS: recursion depth 20\n"
  }
}

<: "=== Recursive Function Tests ===\n"
test_basic_recursion()
test_fibonacci()
test_recursive_sum()
test_recursive_gcd()
test_mutual_recursion()
test_tail_recursive_pattern()
test_recursive_array_sum()
test_recursive_depth()
<: "\n=== All Tests Completed ===\n"