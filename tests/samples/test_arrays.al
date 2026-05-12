#!al
# Test: Array operations

# Create array
arr = (1, 2, 3, 4, 5)

# Test len()
print(arr.len())

# Test get()
print(arr.get(1))
print(arr.get(3))
print(arr.get(5))

# Test empty()
empty_arr = ()
print(empty_arr.empty())
print(arr.empty())

# Iterate with for
for x : arr {
  print(x)
}

# Array of floats
floats = (1.5, 2.5, 3.5)
print(floats.len())
print(floats.get(2))