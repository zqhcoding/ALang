#!al
# Guard: the 'for elem : range(N)' counter-loop specialization must reject
# non-int bounds exactly like the call form. The specialized lowering compares
# `counter < bound` directly, so a float bound silently iterated past the
# documented element count (int 3 < 2.5 still true) and str/bool/void bounds
# fell into the ordering-false fallback with zero iterations and no
# diagnostic. The specialization now type-checks the snapshot bound and
# routes a non-int bound through the real range() call, which raises the
# same TypeError as range(2.5).

threw = ""
try {
  for i : range(2.5) {
    throw "loop-ran"
  }
} catch e : TypeError {
  threw = "TypeError"
} catch e {
  threw = type(e).name
}
assert(threw == "TypeError", %"float bound must raise TypeError like the call form, saw {threw}")

threw = ""
try {
  for j : range("x") {
    throw "loop-ran"
  }
} catch e : TypeError {
  threw = "TypeError"
} catch e {
  threw = type(e).name
}
assert(threw == "TypeError", %"str bound must raise TypeError like the call form, saw {threw}")

threw = ""
try {
  for k : range(true) {
    throw "loop-ran"
  }
} catch e : TypeError {
  threw = "TypeError"
} catch e {
  threw = type(e).name
}
assert(threw == "TypeError", %"bool bound must raise TypeError like the call form, saw {threw}")

# Int bounds still take the specialized loop and iterate the right count.
count = 0
total = 0
for m : range(4) {
  count += 1
  total += m
}
assert(count == 4, %"int bound must iterate its element count, saw {count}")
assert(total == 6, %"specialized loop must yield 0..bound-1, saw {total}")

# A dynamic bound keeps the guard: a variable holding a float fails the same
# way at runtime.
d = 2.5
threw = ""
try {
  for p : range(d) {
    throw "loop-ran"
  }
} catch e : TypeError {
  threw = "TypeError"
} catch e {
  threw = type(e).name
}
assert(threw == "TypeError", %"dynamic float bound must raise TypeError, saw {threw}")

# An assignment-shadowed 'range' drives the loop from its own return value.
shadowed = 0
range = function(n) { return [5, 6] }
for v2 : range(2) {
  shadowed += v2
}
assert(shadowed == 11, %"shadowing 'range' must iterate the shadow's result, saw {shadowed}")

print("for range type guard complete")
