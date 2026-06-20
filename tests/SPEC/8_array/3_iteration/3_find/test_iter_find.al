#!al

# §8.3.3: Find element in array

arr = ["a", "b", "c"]
found = ""
for x : arr {
  if x == "b" {
    found = x
  }
}
assert(found == "b")
<: "PASS: §8.3.3 iteration find\n"
