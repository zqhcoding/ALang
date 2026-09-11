#!al
# Positive companion: annotated multi-assign targets validate statically
# inferable elements against their annotations and skip uninferable ones
# (function-call RHS), matching the plain-assign contract exactly.
a : int, b : str = [1, "x"]
assert(a == 1 && b == "x")
n : list[int], m : str = [[1, 2], "s"]
assert(n[1] == 2 && m == "s")
u : list[list[int]], v : str = [[[1]], "s"]
assert(u[0][0] == 1 && v == "s")
w : list[*], t : int = [[1, "x"], 7]
assert(w[1] == "x" && t == 7)
# Extra RHS elements are ignored, per the unpacking contract.
e : int, f : int = [10, 20, 30, 40]
assert(e == 10 && f == 20)
# Unannotated targets are unconstrained.
g, h = [1, "x"]
assert(g == 1 && h == "x")
# Function-call RHS: element types are not statically knowable, so the
# compile-time check skips them (no runtime re-check, like plain assign).
function Pair() {
  return ["x", 2]
}
p : str, q : int = Pair()
assert(p == "x" && q == 2)
<: "ok"
