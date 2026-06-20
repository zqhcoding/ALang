#!al

# §8.2.3: Index traversal

arr = [1, 2, 3, 4, 5]
i = 0
sum = 0
while i < arr.len {
  sum = sum + arr[i]
  i = i + 1
}
assert(sum == 15)
<: "PASS: §8.2.3 index loop\n"
