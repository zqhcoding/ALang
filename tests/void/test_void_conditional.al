#!al
# Test void is falsy in conditionals

x = void

# void is falsy
if x { <: "VOID_TRUTHY" } else { <: "VOID_FALSY" }

# not void is true (since void is falsy)
r = not x
assert(r == true)

# void in while condition (should not execute)
count = 0
while x {
  count = count + 1
}
assert(count == 0)

# void from dict.get missing key
d = dict("key", 42)
result = d.get("missing")
if result == void {
  <: "dict_missing_is_void"
}

<: "void conditional tests passed!\n"