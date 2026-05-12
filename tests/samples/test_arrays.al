#!alang
# Test: Array/List literal support (using () syntax)

# Simple array creation and access
arr = (1, 2, 3, 4, 5)
print("Array length:")
len = arr.len()
print(len)

print("First element:")
elem1 = arr.get(1)
print(elem1)

print("Third element:")
elem3 = arr.get(3)
print(elem3)

# Empty array
empty_arr = ()
is_empty = empty_arr.empty()
print("Empty array check:")
print(is_empty)

# Double array
d_arr = (1.5, 2.5, 3.5)
print("Double array length:")
d_len = d_arr.len()
print(d_len)

print("Double array first:")
d_elem = d_arr.get(1)
print(d_elem)

print("Array tests complete!")
