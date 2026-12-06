#!al
# Regression guard: annotation inference now covers numeric binary shapes.
# `x : int = 1 + 2` used to infer Unknown and skip the check; it now infers
# int and passes. Division is true division (int / int -> float), so an int
# annotation on a division result must be rejected exactly like a float
# literal. Mixed arithmetic promotes to float; comparisons yield bool.
x : int = 1 + 2
assert(x == 3)
y : bool = 1 == 1
assert(y)
z : int = 10 % 3
assert(z == 1)
w : float = 1 / 2
assert(w == 0.5)
s : string = "a" + "b"
assert(s == "ab")
n : int = -7
assert(n == -7)
<: "infer ok"
