#!al
# Module-prefix class instantiation through a parent-directory import
# (spec 12.1.12 cross-module class instantiation, 12.1.2 path imports, 20.2
# parent-dir canonical naming).
#
# `import ../boxmod` binds the module under its namespace name while the
# canonical module id is "__alc_parent_dir__/boxmod"; cross-module class
# instantiation must resolve the namespace through that canonical id, so
# positional, named and mixed initializers all work -- exactly like
# subdirectory path imports.

import ../boxmod

b = boxmod.Box(7)
assert(b.value == 7 && b.name == "box")

c = boxmod.Box(value=99)
assert(c.value == 99 && c.name == "box")

d = boxmod.Box(5, name="x")
assert(d.value == 5 && d.name == "x")

# Module function with keyword arguments through the same import.
m = boxmod.Make(x=3)
assert(m == 3)

# Positional module-namespace function call.
p = boxmod.Make(9)
assert(p == 9)

# Dynamic receivers (a module object inside a container) keep the runtime
# method-dispatch path.
mods = [boxmod]
assert(mods[0].Make(x=6) == 6)

# Import alias of a parent-directory module.
import ../boxmod as ns
e = ns.Box(value=42)
assert(e.value == 42)
assert(ns.Make(x=4) == 4)

# Function-scope parent-directory import.
function Build() {
  import ../boxmod
  return boxmod.Box(value=8)
}
assert(Build().value == 8)

<: "PASS: parent-directory module class named initializer\n"
