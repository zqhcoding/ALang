#!al
# SPEC 21.3.3: `{}` -- blocks, class/graph bodies, dict/set literals, f-string braces

# code block / function body
function Twice(x) {
  return x * 2
}
assert(Twice(21) == 42)

if true {
  assert(true)
}

# dict literal (colon form)
d = {"a": 1, "b": 2}
assert(d["a"] == 1 && d["b"] == 2)
assert(d.len == 2)

# set literal (comma form, no colon)
s = {1, 2, 3}
assert(s.len == 3)

# empty braces = empty dict, NOT empty set
e = {}
assert(e.len == 0)
assert(type(e) == type({}))

# f-string interpolation braces + escaped braces
x = 7
line = %"value = {x}"
assert(line == "value = 7")
lit = %"{{literal}}"
assert(lit == "{literal}")

<: "PASS: §21.3.3 braces"
