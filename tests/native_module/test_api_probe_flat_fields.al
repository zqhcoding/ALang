#!al
# The Get entry against ALang-created class instances must resolve all three
# attribute storages: declared fields (flatAttrs, positional), dynamic
# attrs (attrs hash) and dict keys. Declared fields carry plain data
# (int/string/void); a void declared field reads back as void, and an
# undeclared name reads back as void too. This is the seam native modules
# use to read ALang data objects (e.g. style/color records) without
# interpreter round-trips.

import api_probe_mod as probe

class Pixel {
    r = 0
    g = 0
    b = 0
    kind = "none"
    label = ""
    missing = void
}

p = Pixel()
p.r = 40
p.g = 44
p.b = 52
p.kind = "rgb"
p.label = "paper"
p.dyn = 7

d = probe.readFields(p)
assert(d["r"] == 40, %"declared int field must read back, got {d["r"]}")
assert(d["g"] == 44, %"declared int field must read back, got {d["g"]}")
assert(d["b"] == 52, %"declared int field must read back, got {d["b"]}")
assert(d["kind"] == "rgb", %"declared string field must read back, got {d["kind"]}")
assert(d["label"] == "paper", %"declared string field must read back, got {d["label"]}")
assert(d["missing"] == void, %"declared void field must read back void, got {d["missing"]}")
assert(d["dyn"] == 7, %"dynamic attr must read back, got {d["dyn"]}")

# Dict keys ride the same Get entry.
dd = {"r": 2, "kind": "k"}
d2 = probe.readFields(dd)
assert(d2["r"] == 2, %"dict key must read back, got {d2["r"]}")
assert(d2["kind"] == "k", %"dict key must read back, got {d2["kind"]}")
assert(d2["missing"] == void, %"absent dict key must read back void")

# A second instance reads independently (no shared-state leakage).
q = Pixel()
q.r = 255
q.kind = "rgb"
d3 = probe.readFields(q)
assert(d3["r"] == 255, %"second instance must read its own fields, got {d3["r"]}")
assert(d3["label"] == "", %"unset string field keeps its class default, got {d3["label"]}")

print("flat-fields OK")
