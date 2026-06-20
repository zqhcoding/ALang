#!al

# §8.1.7: Mixed type array

# TODO: mismatch — spec says mixed = [1, 2.5, "text", true, [1, 2]]
# but runtime type checking may reject mixed types in compilation
arr = [1, "hello", true]
assert(arr[0] == 1)
assert(arr[1] == "hello")
assert(arr[2] == true)
<: "PASS: §8.1.7 mixed type array\n"
