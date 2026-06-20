#!al

# §8.3.2: Cumulative sum

nums = [1, 2, 3, 4, 5]
sum = 0
for n : nums {
  sum = sum + n
}
assert(sum == 15)
<: "PASS: §8.3.2 iteration sum\n"
