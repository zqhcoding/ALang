#!al
# Stage 4 positive: parameterized annotation matrix (SPEC §18.4) as ruled
# Ruling: list/set validate elements (mixed infers wildcard), dict
# validates key/value (target state; base always checked).

# list[T]: homogeneous element types
a : list[str] = ["hello", "world"]
assert(a.len == 2 && a[0] == "hello")
b : list[int] = [1, 2, 3]
assert(b[2] == 3)

# list[*]: annotation-side wildcard accepts ANY element incl. mixed
c : list[*] = [1, "hello", true]
assert(c.len == 3)

# multi-param positional form
d : list[bool, str, int] = [true, "hi", 42]
assert(d[0] == true && d[2] == 42)

# nested container param
e : list[dict] = [{"k": 1}]
assert(e[0]["k"] == 1)

# empty list matches any list annotation (params-empty rule)
f : list[int] = []
assert(f.len == 0)

# dict: base type checked; K/V params participate per #23 ({"k": 1} fits
# dict[str, int] both today and after the fix)
g : dict[str, int] = {"k": 1}
assert(g["k"] == 1)
h : dict[str] = {"k": 1}
assert(h.len == 1)

# dict base mismatch still errors (list value into dict annotation is a
# compile error — pinned in test_no_widening_* style via SPEC suites)

# set: base type annotation accepted; element validation lands with #18
s : set[int] = {1, 2}
assert(s.len == 2)

<: "parametric matrix PASS"
