#!al

# SPEC 9.3.3: Find element in list

lst = ["a", "b", "c"]
found = ""
for x : lst {
  if x == "b" {
    found = x
  }
}
assert(found == "b")
<: "PASS: §9.3.3 iteration find\n"
