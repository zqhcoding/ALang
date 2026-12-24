#!al
# Guard: module-api iteration contract, registration guards and call
# argument validation.
# 1. The iteration stop contract: a callback returning nonzero
#    terminates the traversal after the first visited entry (the Dict arm
#    walked every bucket before the fix - its ForEach lambda's nonzero
#    return only exited the lambda).
# 2. A zero-return callback still visits every entry.
# 3. Function registration reports a rejected row (an empty name, a
#    duplicate name) through its status code and index instead of silently
#    overwriting, and registers nothing from a rejected table.
# 4. Call with a negative argc reports LANG_INVALID_ARG instead of building
#    a huge argument vector.
import api_probe_mod

# 1: early stop visits exactly one entry per container kind.
d = api_probe_mod.dictIterStop()
assert(d == 1, %"dict walk stop contract: expected 1 visited entry, got: {d}")
l = api_probe_mod.listIterStop()
assert(l == 1, %"list walk stop contract: expected 1 visited entry, got: {l}")
s = api_probe_mod.setIterStop()
assert(s == 1, %"set walk stop contract: expected 1 visited entry, got: {s}")

# 2: zero-return callbacks visit everything.
all = api_probe_mod.iterVisitsAll()
assert(all == 1, %"zero-return callback must visit every entry, got: {all}")

# 3: empty name rejected. RegisterFunctions reports the rejected row and
# registers nothing.
code = api_probe_mod.registerEmptyName()
assert(code == 100, %"empty-name row rejected with its index, got: {code}")

# 3b: duplicate name rejected (registerProbeName already exists).
code = api_probe_mod.registerDupName()
assert(code == 100, %"duplicate-name row rejected with its index, got: {code}")

# 3c: the pre-registered function still returns its own result (no overwrite
# slipped through).
v = api_probe_mod.registerProbeName()
assert(v == 7, %"pre-registered function result preserved, got: {v}")

# 3d: a table with one valid row before a rejected row registers nothing.
code = api_probe_mod.registerAtomicTable()
assert(code == 101, %"second row rejected with its index, got: {code}")
registered = api_probe_mod.atomicProbeRegistered()
assert(registered == 0, %"no row of a rejected table is registered, got: {registered}")

# 4: negative argc is a contract violation reported through the status code.
status = api_probe_mod.callFnNegativeArgc(function(x) {
  return x
})
assert(status == 1, %"Call with a negative argc reports LANG_INVALID_ARG, got: {status}")

<: "PASS: module-api iteration contract and registration guards"
