# Cross-module super-call via module-qualified and alias-imported names:
#   import super_call_ns_lib              -> super_call_ns_lib.Base.Touch()
#   import super_call_ns_lib.Base as Foo  -> Foo.Touch()
# SPEC 7.9.4: implicit this stays the current instance in every form.
# Note: dotted bases (class Sub(mod.Base)) are not accepted by the parser,
# so the ns form is exercised as a qualified call inside the method body.
import super_call_ns_lib
import super_call_ns_lib.Base as Foo

class SubNs(Foo) {
  function CallNs() { return super_call_ns_lib.Base.Touch() }
}

class SubAlias(Foo) {
  function CallFoo() { return Foo.Touch() }
}

# 1. aliased symbol import: Foo.Method() inside a method
s2 = SubAlias()
assert(s2.CallFoo() == 1, "Foo.Touch() binds this to the instance")

# 2. plain inherited dispatch on the aliased base
s2b = SubAlias()
assert(s2b.Touch() == 1, "inherited Foo.Touch() via plain dispatch")

# 3. namespace-qualified parent call: mod.Base.Method() inside a method
s1 = SubNs()
assert(s1.CallNs() == 1, "mod.Base.Touch() binds this to the instance")

print("super call ns/alias OK")
