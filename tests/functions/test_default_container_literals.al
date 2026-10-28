#!al
# Function-parameter container-literal defaults (SPEC 6.2.1): list/set/dict
# literals and void are accepted as default values; every call that omits the
# argument observes a FRESH container (the per-call new-value contract, the
# same mechanism as property initializers) - mutable defaults never alias
# across calls.

# Multi-default signature mixing all three container kinds plus a scalar.
function Collect(acc = {}, extra = [1, 2], tags = {"x"}, label = "dflt") {
    acc["k"] = 1
    extra.append(3)
    tags.add("y")
    return [acc, extra, tags, label]
}

# 1. Omitted defaults: each call gets its own containers - no cross-call
# aliasing (the classic shared-mutable-default trap).
a = Collect()
b = Collect()
assert(a[0] != b[0], "dict defaults must not alias across calls")
assert(a[1] != b[1], "list defaults must not alias across calls")
assert(a[2] != b[2], "set defaults must not alias across calls")
assert(a[0]["k"] == 1, "dict default body mutation visible in result")
assert(a[1].len == 3 && b[1].len == 3, "list default append applies per call")
assert(a[2].contains("x") && a[2].contains("y"), "set default carries its literal plus the mutation")
assert(a[3] == "dflt", "scalar default unchanged")

# 2. Explicit arguments override the defaults.
r = Collect({"z": 9}, [7], {"s"}, "given")
assert(r[0]["z"] == 9, "explicit dict overrides the default")
assert(r[1].len == 2 && r[1][0] == 7 && r[1][1] == 3, "explicit list overrides the default; body mutation still applies")
assert(r[2].contains("s") && r[2].contains("y"), "explicit set overrides the default; body mutation still applies")
assert(r[3] == "given", "explicit str overrides the default")

# 3. Mixed positional + keyword call with only some defaults omitted.
m = Collect({"m": 1}, [5])
assert(m[0]["m"] == 1 && m[1].len == 2 && m[2].contains("x"), "partial positional fill keeps remaining defaults")
m2 = Collect(tags={"t"})
assert(m2[2].contains("t") && m2[3] == "dflt", "keyword fill leaves other defaults intact")

# 4. Nested container literals in defaults.
function Deep(d = {"deep": [4, 5], "inner": {"k": "v"}}) {
    return d
}
n1 = Deep()
n2 = Deep()
assert(n1 != n2, "nested defaults must not alias across calls")
assert(n1["deep"][1] == 5 && n1["inner"]["k"] == "v", "nested literal structure preserved")
n1["deep"].append(6)
assert(n2["deep"].len == 2, "mutating one call's nested default leaves others untouched")

# 5. void default: the parameter reads as void when omitted.
function Maybe(v = void) {
    return v == void
}
assert(Maybe(), "omitted void default reads as void")
assert(!Maybe(1), "explicit value overrides the void default")

# 6. Empty container literals are legal defaults too.
function Empty(l = [], d = {}) {
    return [l, d]
}
e = Empty()
assert(e[0].len == 0 && e[1].len == 0, "empty list/dict defaults materialize")

# 7. Existing sentinel-style code keeps working (the pre-feature pattern).
function Sentinel(hostDefaults = "") {
    if hostDefaults == "" {
        hostDefaults = {}
    }
    hostDefaults["filled"] = true
    return hostDefaults
}
s1 = Sentinel()
s2 = Sentinel({"pre": 1})
assert(s1["filled"] == true && !s1.contains("pre"), "sentinel path unchanged")
assert(s2["pre"] == 1 && s2["filled"] == true, "sentinel with explicit dict unchanged")

print("test_default_container_literals: PASS")
