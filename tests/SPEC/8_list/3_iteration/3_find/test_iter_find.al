#!al

# §8.3.3: Find element in list

lst = ["a", "b", "c"]
found = ""
for x : lst {
  if x == "b" {
    found = x
  }
}
assert(found == "b")
<: "PASS: §8.3.3 iteration find\n"
