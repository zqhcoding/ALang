#!al
# Semantics lock for string-subscript edge behavior (JIT coverage work).
#
# The compiled ASCII fast path will side-exit to the interpreter for every
# shape below; this test pins the interpreter contract those side-exits must
# land in: negative-index wrap, IndexError on out-of-range and empty strings,
# UTF-8 codepoint (not byte) indexing, and subscripting a runtime-built
# (non-intern) string base. Dual mode (.jitoff): both JIT settings agree.

# -- negative index wraps from the end
s = "abcdefghijklmnopqrstuvwxyz"
assert(s[-1] == "z")
assert(s[-26] == "a")

# -- positive out-of-range throws IndexError
oob = false
try {
  s[26]
} catch e : IndexError {
  oob = true
}
assert(oob, "s[26] on a 26-char string must throw IndexError")

# -- negative out-of-range throws IndexError
negOob = false
try {
  s[-27]
} catch e : IndexError {
  negOob = true
}
assert(negOob, "s[-27] must throw IndexError")

# -- empty string: any index throws IndexError
empty = ""
emptyOob = false
try {
  empty[0]
} catch e : IndexError {
  emptyOob = true
}
assert(emptyOob, "empty-string subscript must throw IndexError")

# -- non-int index throws TypeError
typeErr = false
try {
  s["x"]
} catch e : TypeError {
  typeErr = true
}
assert(typeErr, "string subscript with non-int index must throw TypeError")

# -- UTF-8 strings index by codepoint, not byte
u = "aé字"
assert(u[0] == "a")
assert(u[1] == "é")
assert(u[2] == "字")
assert(u[-1] == "字")
assert(u.len == 3, "codepoint count, not byte length")

# -- runtime-built (non-intern) string base subscripts correctly
built = "ab" + "cd"
assert(built.len == 4)
assert(built[0] == "a")
assert(built[2] == "c")
assert(built[-1] == "d")
builtOob = false
try {
  built[4]
} catch e : IndexError {
  builtOob = true
}
assert(builtOob, "runtime-built string respects bounds too")

# -- loop over a runtime-built base: hot-loop shape with non-intern base
sumHits = 0 : int
i = 0 : int
while i < built.len {
  if built[i] == "c" {
    sumHits = sumHits + 1
  }
  i = i + 1
}
assert(sumHits == 1, "exactly one 'c' in the built string")

<: "PASS: test_str_subscript_edge_equiv"
