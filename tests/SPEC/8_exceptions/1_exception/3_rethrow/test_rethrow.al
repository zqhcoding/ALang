#!al
# SPEC 8.1.3: rethrow (bare throw in catch)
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

<: "PASS: §8.1.3 rethrow\n"
