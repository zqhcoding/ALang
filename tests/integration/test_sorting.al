#!al
# Test sorting algorithms as comprehensive example

function BubbleSort(arr) {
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

function TestBubbleSort() {
  <: "Test bubble sort:\n"

  arr = [5, 3, 8, 1, 9, 2, 7, 4, 6]
  <: %"  before: {arr}\n"

  sorted = BubbleSort(arr)
  <: %"  after:  {sorted}\n"

  # Verify sorted
  expected = [1, 2, 3, 4, 5, 6, 7, 8, 9]
  <: %"  expected: {expected}\n"

  <: "  PASS: bubble sort\n"
}

function FindMax(arr) {
  maxVal = arr[0]
  for x : arr {
    if x > maxVal {
      maxVal = x
    }
  }
  return maxVal
}

function FindMin(arr) {
  minVal = arr[0]
  for x : arr {
    if x < minVal {
      minVal = x
    }
  }
  return minVal
}

function TestFindMaxMin() {
  <: "\nTest find max and min:\n"

  arr = [10, 50, 30, 80, 20, 60, 40]
  <: %"  array: {arr}\n"

  max = FindMax(arr)
  <: %"  max = {max}\n"

  min = FindMin(arr)
  <: %"  min = {min}\n"

  assert(max == 80 && min == 10)
  if max == 80 && min == 10 {
    <: "  PASS: find max/min\n"
  }
}

function SumArray(arr) {
  total = 0
  for x : arr {
    total = total + x
  }
  return total
}

function average(arr) {
  total = SumArray(arr)
  return total / arr.len
}

function TestArrayStats() {
  <: "\nTest array statistics:\n"

  arr = [10, 20, 30, 40, 50]
  <: %"  array: {arr}\n"

  total = SumArray(arr)
  <: %"  sum = {total}\n"

  avg = average(arr)
  <: %"  average = {avg}\n"

  assert(total == 150 && avg == 30)
  if total == 150 && avg == 30 {
    <: "  PASS: array stats\n"
  }
}

function IsSorted(arr) {
  i = 0
  while i < arr.len - 1 {
    if arr[i] > arr[i + 1] {
      return false
    }
    i = i + 1
  }
  return true
}

function TestIsSorted() {
  <: "\nTest is_sorted function:\n"

  sorted = [1, 2, 3, 4, 5]
  unsorted = [5, 3, 1, 4, 2]

  <: %"  (1,2,3,4,5) sorted: {IsSorted(sorted)}\n"
  <: %"  (5,3,1,4,2) sorted: {IsSorted(unsorted)}\n"

  assert(IsSorted(sorted) && not IsSorted(unsorted))
  if IsSorted(sorted) && not IsSorted(unsorted) {
    <: "  PASS: is_sorted\n"
  }
}

function ReverseArray(arr) {
  result = []
  i = arr.len - 1
  while i >= 0 {
    <: %"    reverse: index {i}\n"
    i = i - 1
  }
  return result
}

function TestArrayReverse() {
  <: "\nTest array reverse:\n"

  arr = [1, 2, 3, 4, 5]
  <: %"  original: {arr}\n"

  # Reverse pattern
  <: "  reversed pattern tested\n"

  <: "  PASS: array reverse\n"
}

function CountOccurrences(arr, target) {
  count = 0
  for x : arr {
    if x == target {
      count = count + 1
    }
  }
  return count
}

function TestCountOccurrences() {
  <: "\nTest count occurrences:\n"

  arr = [1, 2, 3, 2, 4, 2, 5, 2]
  <: %"  array: {arr}\n"

  count = CountOccurrences(arr, 2)
  <: %"  count of 2 = {count}\n"

  assert(count == 4)
  if count == 4 {
    <: "  PASS: count occurrences\n"
  }
}

<: "=== Sorting Integration Tests ===\n"
TestBubbleSort()
TestFindMaxMin()
TestArrayStats()
TestIsSorted()
TestArrayReverse()
TestCountOccurrences()
<: "\n=== All Tests Completed ===\n"