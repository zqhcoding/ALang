#!al
# Stage 3 parser: `:` serves four grammar roles (SPEC §17.4) — the parser
# must disambiguate by context. Per-role deep semantics live in their SPEC
# suites (9.7 slices, 10.1 dict, 3.3 annotations, 5.2 for-in); this file
# pins that all roles coexist and parse in one program.

# role 1: slice separators (start:end:step)
arr = [0, 1, 2, 3, 4, 5]
assert(arr[1:4].len == 3)
assert(arr[::2].len == 3)
assert(arr[::-1][0] == 5)

# role 2: dict key-value separator
d = {"k": 1, "nested": {"in": 2}}
assert(d["nested"]["in"] == 2)

# role 3: type annotations (prefix / postfix / decl / return / param)
a : int = 5
assert(a == 5)
b = 6 : int
assert(b == 6)
c : list[str]
c = ["x"]
assert(c[0] == "x")

function Typed(x : int) : int {
  return x + 1
}
assert(Typed(1) == 2)

# role 4: for-in separator
total = 0
for v : arr {
  total += v
}
assert(total == 15)

# all roles inside one function body
function ColonSoup(lst) : int {
  acc : int = 0
  for item : lst[0:3] {
    acc += item
  }
  m = {"sum": acc}
  return m["sum"]
}
assert(ColonSoup(arr) == 3)

<: "colon disambiguation PASS"
