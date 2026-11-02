#!al
# SPEC §5.2.2: for-in iterator expression is evaluated exactly ONCE
# (one-time snapshot semantics). Side-effecting iterators must not be
# re-executed per iteration.

calls = 0
function Make() {
  extern calls
  calls = calls + 1
  return [1, 2, 3]
}

s = 0
for x : Make() {
  s = s + x
}
assert(calls == 1)
assert(s == 6)

# Reversed iteration over an expression also evaluates it once
rcalls = 0
function Rev() {
  extern rcalls
  rcalls = rcalls + 1
  return [1, 2, 3]
}
acc = 0
for w : ~Rev() {
  acc = acc * 10 + w
}
assert(rcalls == 1)
assert(acc == 321)

# `~` in for-loops is compile-time sugar: descending index over the ORIGINAL
# object, no reversed copy — body mutations through aliases are visible
M = [10, 20, 30]
seen = []
for t : ~M {
  seen.append(t)
  M[0] = M[0] + 1000
}
assert(seen.len == 3)
assert(seen[0] == 30 && seen[1] == 20 && seen[2] == 2010)

<: "PASS: §9.3 iterator evaluated once\n"
