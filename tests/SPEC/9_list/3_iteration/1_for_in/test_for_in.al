#!al

# SPEC 9.3.1: for-in iteration

lst = [10, 20, 30, 40, 50]
sum = 0
for x : lst {
  sum = sum + x
}
assert(sum == 150)
<: "PASS: §9.3.1 for-in iteration\n"
