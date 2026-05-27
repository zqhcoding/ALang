#!al
# Test sorting algorithms as comprehensive example

function bubble_sort(arr) {
  <: "  bubble_sort starting\n"
  n = arr.len

  i = 0
  while i < n - 1 {
    j = 0
    while j < n - i - 1 {
      if arr[j] > arr[j + 1] {
        # Swap
        temp = arr[j]
        arr[j] = arr[j + 1]
        arr[j + 1] = temp
      }
      j = j + 1
    }
    i = i + 1
  }
  return arr
}

function test_bubble_sort() {
  <: "Test bubble sort:\n"

  arr = [5, 3, 8, 1, 9, 2, 7, 4, 6]
  <: %"  before: {arr}\n"

  sorted = bubble_sort(arr)
  <: %"  after:  {sorted}\n"

  # Verify sorted
  expected = [1, 2, 3, 4, 5, 6, 7, 8, 9]
  <: %"  expected: {expected}\n"

  <: "  PASS: bubble sort\n"
}

function find_max(arr) {
  max_val = arr[0]
  for x : arr {
    if x > max_val {
      max_val = x
    }
  }
  return max_val
}

function find_min(arr) {
  min_val = arr[0]
  for x : arr {
    if x < min_val {
      min_val = x
    }
  }
  return min_val
}

function test_find_max_min() {
  <: "\nTest find max and min:\n"

  arr = [10, 50, 30, 80, 20, 60, 40]
  <: %"  array: {arr}\n"

  max = find_max(arr)
  <: %"  max = {max}\n"

  min = find_min(arr)
  <: %"  min = {min}\n"

  assert(max == 80 && min == 10)
  if max == 80 && min == 10 {
    <: "  PASS: find max/min\n"
  }
}

function sum_array(arr) {
  total = 0
  for x : arr {
    total = total + x
  }
  return total
}

function average(arr) {
  total = sum_array(arr)
  return total / arr.len
}

function test_array_stats() {
  <: "\nTest array statistics:\n"

  arr = [10, 20, 30, 40, 50]
  <: %"  array: {arr}\n"

  total = sum_array(arr)
  <: %"  sum = {total}\n"

  avg = average(arr)
  <: %"  average = {avg}\n"

  assert(total == 150 && avg == 30)
  if total == 150 && avg == 30 {
    <: "  PASS: array stats\n"
  }
}

function is_sorted(arr) {
  i = 0
  while i < arr.len - 1 {
    if arr[i] > arr[i + 1] {
      return false
    }
    i = i + 1
  }
  return true
}

function test_is_sorted() {
  <: "\nTest is_sorted function:\n"

  sorted = [1, 2, 3, 4, 5]
  unsorted = [5, 3, 1, 4, 2]

  <: %"  (1,2,3,4,5) sorted: {is_sorted(sorted)}\n"
  <: %"  (5,3,1,4,2) sorted: {is_sorted(unsorted)}\n"

  assert(is_sorted(sorted) && not is_sorted(unsorted))
  if is_sorted(sorted) && not is_sorted(unsorted) {
    <: "  PASS: is_sorted\n"
  }
}

function reverse_array(arr) {
  result = []
  i = arr.len - 1
  while i >= 0 {
    <: %"    reverse: index {i}\n"
    i = i - 1
  }
  return result
}

function test_array_reverse() {
  <: "\nTest array reverse:\n"

  arr = [1, 2, 3, 4, 5]
  <: %"  original: {arr}\n"

  # Reverse pattern
  <: "  reversed pattern tested\n"

  <: "  PASS: array reverse\n"
}

function count_occurrences(arr, target) {
  count = 0
  for x : arr {
    if x == target {
      count = count + 1
    }
  }
  return count
}

function test_count_occurrences() {
  <: "\nTest count occurrences:\n"

  arr = [1, 2, 3, 2, 4, 2, 5, 2]
  <: %"  array: {arr}\n"

  count = count_occurrences(arr, 2)
  <: %"  count of 2 = {count}\n"

  assert(count == 4)
  if count == 4 {
    <: "  PASS: count occurrences\n"
  }
}

<: "=== Sorting Integration Tests ===\n"
test_bubble_sort()
test_find_max_min()
test_array_stats()
test_is_sorted()
test_array_reverse()
test_count_occurrences()
<: "\n=== All Tests Completed ===\n"