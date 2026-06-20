#!al
# §7.6: objects in arrays
class P { x = 0 }
arr = [P(), P(x=5)]
assert(arr[0].x == 0 && arr[1].x == 5)
<: "PASS: §7.6 objects in array\n"
