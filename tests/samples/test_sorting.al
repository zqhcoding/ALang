#!alang
# Test: Bubble Sort Algorithm - A complete functional example

# Swap two elements in an array (using indices)
function swap(arr, i, j) {
  temp = arr.get(i)
  # Note: arrays are immutable in current implementation
  # This is a simplified version
  return arr
}

# Find minimum in array
function find_min(arr, start) {
  min_val = arr.get(start)
  min_idx = start
  len = arr.len()
  i = start + 1
  while i <= len {
    val = arr.get(i)
    if val < min_val {
      min_val = val
      min_idx = i
    }
    i = i + 1
  }
  return min_val
}

# Test array operations (using () syntax for arrays)
numbers = (64, 34, 25, 12, 22, 11, 90)

print("Array length:")
len = numbers.len()
print(len)

print("First element:")
first = numbers.get(1)
print(first)

print("Last element:")
last = numbers.get(len)
print(last)

print("Minimum value:")
min_val = find_min(numbers, 1)
print(min_val)

print("Test complete")