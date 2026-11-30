#!al
# Guard: module-api iteration contract, registration guards and call
# argument validation.
# 1. DictIter/ListIter/SetIter stop contract: a callback returning nonzero
#    terminates the traversal after the first visited entry (the Dict arm
#    walked every bucket before the fix - its ForEach lambda's nonzero
#    return only exited the lambda).
# 2. A zero-return callback still visits every entry.
# 3. RegisterFunctionN rejects an empty name and a duplicate name with a
#    RuntimeError instead of silently overwriting.
# 4. CallFunction with a negative argc raises a TypeError instead of
#    building a huge argument vector.
import api_probe_mod

# 1: early stop visits exactly one entry per container kind.
d = api_probe_mod.dictIterStop()
assert(d == 1, %"DictIter stop contract: expected 1 visited entry, got: {d}")
l = api_probe_mod.listIterStop()
assert(l == 1, %"ListIter stop contract: expected 1 visited entry, got: {l}")
s = api_probe_mod.setIterStop()
assert(s == 1, %"SetIter stop contract: expected 1 visited entry, got: {s}")

# 2: zero-return callbacks visit everything.
all = api_probe_mod.iterVisitsAll()
assert(all == 1, %"zero-return callback must visit every entry, got: {all}")

# 3: empty name rejected.
ok = false
try {
  api_probe_mod.registerEmptyName()
} catch e {
  ok = true
  assert(%"{e}".contains("empty function name"), %"empty-name error text, got: {e}")
}
assert(ok, "RegisterFunctionN with an empty name must raise")

# 3b: duplicate name rejected (registerProbeName already exists).
ok = false
try {
  api_probe_mod.registerDupName()
} catch e {
  ok = true
  assert(%"{e}".contains("already registered"), %"duplicate-name error text, got: {e}")
}
assert(ok, "duplicate RegisterFunctionN name must raise")

# 3c: the pre-registered function still returns its own result (no overwrite
# slipped through).
v = api_probe_mod.registerProbeName()
assert(v == 7, %"pre-registered function result preserved, got: {v}")

# 4: negative argc is a catchable TypeError.
ok = false
try {
  api_probe_mod.callFnNegativeArgc(function(x) {
    return x
  })
} catch e {
  ok = true
  assert(%"{e}".contains("negative argument count"), %"negative argc error text, got: {e}")
}
assert(ok, "CallFunction with negative argc must raise a TypeError")

<: "PASS: module-api iteration contract and registration guards"
