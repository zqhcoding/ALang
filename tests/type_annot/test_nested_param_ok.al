#!al
# Positive companion: nested parameterized annotations enforce inner
# element types at every depth and accept every legal nested shape.
n1 : list[list[str]] = [["a", "b"], ["c"]]
assert(n1[0][1] == "b")
n2 : list[list[*]] = [["a", 5], [true, 2.5]]
assert(n2[1][0] == true)
n3 : list[list[list[int]]] = [[[1], [2, 3]], [[4]]]
assert(n3[0][1][1] == 3)
n4 : list[dict[str, int]] = [{"a": 1}, {"b": 2, "c": 3}]
assert(n4[1]["c"] == 3)
n5 : list[set[int]] = [{1, 2}, {3}]
assert(n5[0].len == 2)
# Multi-assign annotated targets share the same resolution rules.
a : int, b : str = [1, "x"]
assert(a == 1 && b == "x")
<: "ok"
