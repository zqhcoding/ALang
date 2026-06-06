# Test new VM intrinsics: len, range, chr, ord, abs, min, max

# len() - string
<: len("hello")
<: "\n"
# len() - list
<: len([1, 2, 3])
<: "\n"
# len() - dict
<: len({"a": 1, "b": 2, "c": 3})
<: "\n"

# range() - iteration
for i : range(3) {
  <: i <: " "
}
<: "\n"
for i : range(5, 8) {
  <: i <: " "
}
<: "\n"
for i : range(0, 10, 3) {
  <: i <: " "
}
<: "\n"
for i : range(5, 1, -2) {
  <: i <: " "
}
<: "\n"

# chr() and ord()
<: chr(65)
<: "\n"
<: ord("A")
<: "\n"
<: ord("Z")
<: "\n"
<: chr(48)
<: "\n"

# abs()
<: abs(-42)
<: "\n"
<: abs(-3.14)
<: "\n"
<: abs(5)
<: "\n"

# min() and max()
<: min(3, 7)
<: "\n"
<: max(3, 7)
<: "\n"
<: min(1.5, 2.5)
<: "\n"
<: max(1, 2.5)
<: "\n"