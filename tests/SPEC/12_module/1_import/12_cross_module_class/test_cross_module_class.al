#!al
# SPEC §12.1.12: cross-module class instantiation

import defmod

# namespace-qualified instantiation, positional init
b = defmod.Box(42)
assert(b.value == 42)

# named-argument init
b2 = defmod.Box(value=99)
assert(b2.value == 99)

# imported class symbol used directly
import defmod.Box
c = Box(99)
assert(c.value == 99)

# aliased module import
import defmod as dm
d = dm.Box(7)
assert(d.value == 7)

# assign-then-call
local = defmod.Box
e = local(5)
assert(e.value == 5)

<: "PASS: §12.1.12 cross-module class instantiation"
