# Pin: waitAll/waitAny validate every list element as a coroutine handle even
# when the list is a pure-int list (intMode storage keeps elements out of the
# object vector; the intrinsics must flush before validating).
# SPEC 13.2.5/13.2.6: non-handle elements raise TypeError.

try {
  waitAll([1, 2])
  assert(false, "waitAll accepted a pure-int list")
} catch e {
  assert(type(e).name == "TypeError", "waitAll int list: " + type(e).name)
}

try {
  waitAll([1])
  assert(false, "waitAll accepted a single-int list")
} catch e {
  assert(type(e).name == "TypeError", "waitAll single int: " + type(e).name)
}

try {
  waitAny([1])
  assert(false, "waitAny accepted a pure-int list")
} catch e {
  assert(type(e).name == "TypeError", "waitAny int list: " + type(e).name)
}

# Mixed int/handle lists keep the strict contract too.
try {
  waitAll([1, 2].map(function(x) { return x }))
  assert(false, "waitAll accepted a mapped int list")
} catch e {
  assert(type(e).name == "TypeError", "waitAll mapped int list: " + type(e).name)
}

# str/bool element validation (existing behavior, non-intMode path).
try {
  waitAll(["x"])
  assert(false, "waitAll accepted a str element")
} catch e {
  assert(type(e).name == "TypeError", "waitAll str element: " + type(e).name)
}

print("PASS wait int-list TypeError")
