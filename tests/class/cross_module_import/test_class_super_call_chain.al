# Doubly cross-module super-call chain: Sub -> Base (module B) -> Grand
# (module A). SPEC 7.9.4: qualified calls bind this to the instance, for
# every ancestor reachable through the chain, with positional and keyword
# arguments.
import super_call_chain_b_lib.Base
import super_call_chain_a_lib.Grand as Grand

class Sub(Base) {
  function CallBase() { return Base.Touch() }
  function CallGrandPos() { return Grand.GAdd(2) }
  function CallGrandKw() { return Grand.GAdd(2, y = 5) }
  function CallInheritedKw() { return Base.GAdd(2, y = 5) }
}

s = Sub()

# 1. direct parent (module B), this-attr mutation
assert(s.CallBase() == 1, "Base.Touch() binds this to the instance")

# 2. grandparent (module A) reached through the chain, default arg
assert(s.CallGrandPos() == 3, "Grand.GAdd(2) uses default y=1 on the instance")

# 3. grandparent with kwargs reordered across the chain
assert(s.CallGrandKw() == 10, "Grand.GAdd(2, y = 5) reorders kwargs on the instance")

# 4. kw on a method INHERITED by the parent: Base.GAdd resolves through the
#    cross-module MRO (same-module classes resolve this via the merged table)
s3 = Sub()
assert(s3.CallInheritedKw() == 7, "Base.GAdd(2, y = 5) resolves through the chain MRO")

# 5. plain inherited dispatch still sees mutated attrs
s2 = Sub()
s2.CallBase()
assert(s2.b == 1 && s2.g == 0, "chain calls mutate the instance attributes")

print("super call chain kw OK")
