#!al
# SPEC 3.7: parameterized type annotations
a : list[str] = ["hello", "world"]
assert(a[0] == "hello")

b : list[*] = [1, "hello", true]
assert(b[0] == 1)

c : list[bool, str, int] = [true, "hi", 42]
assert(c[2] == 42)

d : list[dict] = [{"k": 1}]
assert(d[0]["k"] == 1)

e : dict = {"k": 1}
assert(e["k"] == 1)

<: "PASS: §3.7 param type annotations\n"
