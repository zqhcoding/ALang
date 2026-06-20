#!al
# §8.1.7: Mixed type array
arr = [1, 2.5, "text", true, [1, 2]]
assert(arr[0] == 1)
assert(arr[1] == 2.5)
assert(arr[2] == "text")
assert(arr[3] == true)
assert(arr[4][1] == 2)
<: "PASS: §8.1.7 mixed type array\n"
