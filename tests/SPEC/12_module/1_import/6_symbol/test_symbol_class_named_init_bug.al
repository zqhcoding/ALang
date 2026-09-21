#!al
# Named initializer through a symbol-imported class (spec 12.1.12 cross-module
# class instantiation, 12.1.3 symbol import binds the symbol value, 7.2.2/7.3
# named initialization and aliases).
#
# A symbol-imported class is a class-valued alias, so `Box(value=99)` must
# follow the same named-initializer semantics as a module-prefix call. The
# compiler has no attribute table for another unit's class, so binding is
# deferred to the runtime keyword-arg path (classCode.argNames).

import helper.Box
import helper.Box as B

b = Box(value=99)
assert(b.value == 99)

c = B(value=99)
assert(c.value == 99)

# Positional initialization through the same imports keeps working.
d = Box(7)
assert(d.value == 7)

# Mixed positional + named arguments bind by attribute order.
e = Box(5, name="x")
assert(e.value == 5 && e.name == "x")

f = B(6, name="y")
assert(f.value == 6 && f.name == "y")

# A value alias of the symbol-imported class follows 7.3.
G = Box
g = G(value=11)
assert(g.value == 11)

<: "PASS: symbol-imported class named initializer applies attr=val arguments\n"
