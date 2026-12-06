#!al
# Regression guard: the keyword-call path only recognized scalar defaults
# when reordering arguments, so `f(1, c = 9)` on
# `function f(a, b = [1, 2], c = 5)` failed to compile with "missing
# required argument 'b'" while the positional form `f(1)` worked. The
# static matcher now accepts the same default set as the runtime: container
# aggregates (fresh container per fill) and the void literal.
function f(a, b = [1, 2], c = 5) {
  return [a, b, c]
}

r1 = f(1)
assert(r1[0] == 1 && r1[1][0] == 1 && r1[1][1] == 2 && r1[2] == 5)

r2 = f(1, c = 9)
assert(r2[0] == 1 && r2[1][0] == 1 && r2[1][1] == 2 && r2[2] == 9)

r3 = f(1, 8)
assert(r3[0] == 1 && r3[1] == 8 && r3[2] == 5)

function g(x = void) {
  return x == void
}

assert(g())
assert(g(x = void))

# Mutable defaults never alias across calls, including through the kw path.
function h(acc = [], item = "x") {
  acc.append(item)
  return acc.len
}

assert(h() == 1)
assert(h() == 1)
assert(h(item = "y") == 1)
<: "kw aggregate defaults ok"
