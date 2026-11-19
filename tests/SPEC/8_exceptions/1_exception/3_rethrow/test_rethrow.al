#!al
# rethrow (bare throw in catch)
outer = false
try {
  try { throw "deep" } catch e { throw }
} catch e {
  outer = true
}
assert(outer)

inner = false
try {
  try { throw 99 } catch e { throw }
} catch e {
  inner = (e == 99)
}
assert(inner)

<: "PASS: rethrow\n"
