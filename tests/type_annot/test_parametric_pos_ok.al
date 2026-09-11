#!al
# Positive companion: parameterized annotation checks accept every legal
# shape — wildcard params, nested containers, positional multi-param with
# exact element count, and columnar dict params over multiple entries.
l1 : list[*] = [1, "a", true]
assert(l1.len == 3)
l2 : list[list[str]] = [["a", "b"], ["c"]]
assert(l2[0][1] == "b")
l3 : list[int, str] = [7, "x"]
assert(l3[0] == 7 && l3[1] == "x")
d : dict[str, int] = {"a": 1, "b": 2, "c": 3}
assert(d["c"] == 3)
s : set[str] = {"x", "y"}
assert(s.len == 2)
<: "ok"
