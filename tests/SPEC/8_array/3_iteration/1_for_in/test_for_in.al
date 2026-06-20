#!al

# §8.3.1: for-in iteration

arr = [10, 20, 30, 40, 50]
sum = 0
for x : arr {
  sum = sum + x
}
assert(sum == 150)
<: "PASS: §8.3.1 for-in iteration\n"
