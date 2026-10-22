# Spec 4.9 ternary conditional operator: syntax, laziness, precedence, associativity

# Basic selection (both branches)
r = true ? "T" : "F"
assert(r == "T", %"true branch, got {r}")
r = false ? "T" : "F"
assert(r == "F", %"false branch, got {r}")

# The user-shaped case: slice branches (spec 4.9 example)
path = "/home/user/notes.txt"
slash = path.rfind("/")
dir = slash >= 0 ? path[0:slash] : "."
base = slash >= 0 ? path[slash + 1:len(path)] : path
assert(dir == "/home/user", %"dir={dir}")
assert(base == "notes.txt", %"base={base}")
noslash = "file.txt"
dir2 = noslash.rfind("/") >= 0 ? "has" : "."
base2 = noslash.rfind("/") >= 0 ? "has" : noslash
assert(dir2 == ".", %"dir2={dir2}")
assert(base2 == "file.txt", %"base2={base2}")

# Laziness: only the selected branch runs (same short-circuit family as && / ||)
sideEffect = 0

function Bump(tag) {
    extern sideEffect
    sideEffect = sideEffect + 1
    return tag
}

v = false ? Bump("t") : Bump("f")
assert(v == "f", "lazy else branch value")
assert(sideEffect == 1, %"exactly one branch evaluated, got {sideEffect}")
v = true ? Bump("t") : Bump("f")
assert(v == "t", "lazy then branch value")
assert(sideEffect == 2, %"exactly one branch evaluated again, got {sideEffect}")

# Precedence: below ||, condition parses as a full expression
m = 1 || false ? "x" : "y"
assert(m == "x", %"precedence below ||, got {m}")
m = false || true ? "x" : "y"
assert(m == "x", %"precedence below || (2), got {m}")

# Right associativity: a ? b : c ? d : e == a ? b : (c ? d : e)
r = false ? "A" : true ? "B" : "C"
assert(r == "B", %"right associative, got {r}")
r = false ? "A" : false ? "B" : "C"
assert(r == "C", %"right associative (2), got {r}")
r = true ? "A" : false ? "B" : "C"
assert(r == "A", %"right associative (3), got {r}")

# Parenthesized grouping still works
nested = (1 > 0 ? 10 : 20) + 1
assert(nested == 11, "parenthesized ternary in arithmetic")

# Ternary as call argument, return value, dict value, subscript index
function Max2(x, y) {
    return x > y ? x : y
}

assert(Max2(3, 9) == 9, "ternary in return (max)")
assert(Max2(7, 2) == 7, "ternary in return (min)")
d = {"mode": 1 > 0 ? "fast" : "slow"}
assert(d["mode"] == "fast", "ternary in dict value")
arr = [1, 2, 3]
idx = arr[1 > 0 ? 2 : 0]
assert(idx == 3, "ternary as subscript index")

# Ternary inside f-string interpolation
n = 5
tag = %"n is {n % 2 == 0 ? "even" : "odd"}"
assert(tag == "n is odd", %"f-string ternary: {tag}")

# Truthiness follows condition context rules (empty string is falsy)
r = "" ? "nonempty" : "empty"
assert(r == "empty", %"empty string condition, got {r}")
r = "x" ? "nonempty" : "empty"
assert(r == "nonempty", %"non-empty string condition, got {r}")

<: "PASS: §4.9 ternary conditional operator\n"
