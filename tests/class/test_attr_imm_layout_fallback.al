#!al
# Guard: a fused this.attr site whose receiver class was compiled against an
# older layout of the defining class (stale entry cache after the imported
# module gained an attribute) must not write a same-numbered slot of a
# different attr. The layout remap reports the missing attribute, the fused
# handlers fall back to the generic name-keyed ones, and the write lands on
# a dynamic attribute instead of corrupting the receiver's z slot. Before
# the fallback the store silently went to the z slot (z read back as the
# stored value, the new attribute nowhere).

import fs
import os
import sys

dirOf = "tests/class/stale_layout"
modPath = dirOf + "/stale_layout_mod.al"
childPath = dirOf + "/stale_layout_child.al"

modV1 = "class Base {\n  x = 0\n  y = 0\n  function F() {\n    this.x = this.x + 1\n    return this.x\n  }\n}\n"
modV2 = "class Base {\n  x = 0\n  y = 0\n  w = 0\n  function F() {\n    this.w = 41\n    return this.w\n  }\n}\n"

try {
  fs.removeTree(dirOf + "/.alc")
} catch e {
  # Fresh fixture: no cache yet.
}
fs.writeFile(modPath, modV1)

out1 = os.popen(%"{sys.executable} {childPath} 2>&1", "r")
assert(out1.contains("F=1 w=<missing> z=5"), %"phase 1 (fresh child) unexpected:\n{out1}")

fs.writeFile(modPath, modV2)
out2 = os.popen(%"{sys.executable} {childPath} 2>&1", "r")
assert(out2.contains("F=41 w=41 z=5"), %"phase 2 (stale child layout) unexpected:\n{out2}")

# Leave the fixture module in its committed v1 shape.
fs.writeFile(modPath, modV1)
print("attr-imm stale-layout fallback guard complete")
