#!al

# Index traversal

lst = [1, 2, 3, 4, 5]
i = 0
sum = 0
while i < lst.len {
  sum = sum + lst[i]
  i = i + 1
}
assert(sum == 15)
<: "PASS: index loop\n"
