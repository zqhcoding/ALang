#!al

# Find element in list

lst = ["a", "b", "c"]
found = ""
for x : lst {
  if x == "b" {
    found = x
  }
}
assert(found == "b")
<: "PASS: iteration find\n"
