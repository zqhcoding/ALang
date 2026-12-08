#!al
# Guard: dict keys hash and compare with bit-exact double semantics, so a
# quiet NaN (bit-identical across every math.nan read) dedups to one entry
# and contains() finds it even though NaN never compares equal in arithmetic,
# int 0 and float 0.0 stay distinct keys because int/float never inter-hash,
# merging a dict into itself is safe (every key exists, so nothing rehashes
# while the merge walks its own entries), pop() with a default returns the
# default value as-is without invoking it, and the absent setdefault,
# popitem, and update methods raise AttributeError naming the method (with
# the did-you-mean hint when a close candidate exists) instead of being
# silently emulated.
failures = ""

# Arm 1: quiet NaN keys dedup to one entry.
import math
d = dict()
d[math.nan] = 1
d[math.nan] = 2
assert(d.len == 1, "two math.nan stores must land in one entry; got len " + str(d.len))
assert(d.contains(math.nan), "the NaN key must be findable")
assert(d[math.nan] == 2, "the last store must win; got: " + str(d[math.nan]))

s = {math.nan}
s.add(math.nan)
assert(s.len == 1, "a set must also dedup the bit-identical NaN; got len " + str(s.len))

# Arm 2: int 0 and float 0.0 are distinct keys.
d2 = dict()
d2[0] = "int"
d2[0.0] = "float"
assert(d2.len == 2, "int 0 and float 0.0 must be distinct keys; got len " + str(d2.len))
assert(d2[0] == "int", "the int 0 key must survive")
assert(d2[0.0] == "float", "the float 0.0 key must survive")

# Arm 3: self-merge is safe and a no-op for existing keys.
d3 = {"a": 1, "b": 2}
d3.merge(d3)
assert(d3.len == 2, "self-merge must not grow the dict")
assert(str(d3) == "{a: 1, b: 2}", "self-merge must keep the values; got: " + str(d3))

# Arm 4: pop() with a default returns it as-is (callables are not invoked).
fn = function() {
    return 99
}
d4 = {"a": 1}
r = d4.pop("zz", fn)
assert(r == fn, "the default must be returned as-is, not called")
assert(d4.pop("zz", 7) == 7, "a plain default must come back unchanged")

# Arm 5: absent dict methods raise AttributeError; the message names the
# method and carries the did-you-mean hint when a close candidate exists.
raised = ""
try {
    dict().setdefault("k", 1)
} catch e : AttributeError {
    raised = str(e)
}
assert(raised != "", "setdefault must raise AttributeError")
assert(raised.contains("setdefault"), "the message must name the method")

raised = ""
try {
    dd = {"a": 1}
    dd.popitem()
} catch e : AttributeError {
    raised = str(e)
}
assert(raised != "", "popitem must raise AttributeError")
assert(raised.contains("popitem"), "the message must name the method")
assert(raised.contains("did you mean"), "popitem must carry the did-you-mean hint (pop is close)")

raised = false
try {
    dict().update({"a": 1})
} catch e : AttributeError {
    raised = true
}
assert(raised, "update must raise AttributeError")

raised = false
try {
    dict().update({"a": 1})
} catch e : AttributeError {
    raised = true
}
assert(raised, "update must raise AttributeError")

if failures != "" {
    assert(false, failures)
}
<: "test_dict_nan_keys_and_guards: PASS"
