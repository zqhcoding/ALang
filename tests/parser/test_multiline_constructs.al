#!al
# Stage 3 parser: multi-line constructs — call arguments, array/dict/set
# literals, and nested calls may span lines freely.

function Add3(a, b, c) {
  return a + b + c
}

# call arguments across lines
r = Add3(
  1,
  2,
  3
)
assert(r == 6)

# call inside call across lines
r2 = Add3(
  Add3(1, 1, 1),
  2,
  3
)
assert(r2 == 8)

# array literal across lines
arr = [
  1,
  2,
  3
]
assert(arr.len == 3 && arr[2] == 3)

# dict literal across lines
d = {
  "a": 1,
  "b": 2
}
assert(d.len == 2 && d["b"] == 2)

# set literal across lines
s = {
  1,
  2
}
assert(s.len == 2)

<: "multiline constructs PASS"
