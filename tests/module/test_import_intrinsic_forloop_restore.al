#!al
# Guard: a module-level for-in whose element name reuses an import binding
# that itself occupies an intrinsic slot (`import import_shadow/bool` binds
# `bool`, which is also a builtin function name) must keep working end to end:
#   - in-loop reads resolve to the iterated element,
#   - the module namespace binding is restored after the loop,
#   - the intrinsic-name shadow registered by the import stays in effect.
import import_shadow/bool

seen = []
for bool : [7, 8] {
    seen.append(bool)
}
assert(seen[0] == 7 && seen[1] == 8, "in-loop element shadowing works")

# Post-loop the import namespace is restored over the last element value.
assert(type(bool).name != "intrinsic", %"post-loop 'bool' must not fall back to the intrinsic, got {type(bool).name}")

# A second loop over the same name restores again. Module-level loop
# closures read the element through the live global slot (module globals
# are live views, not upvalues), so a closure observes the last element.
marker = void
for bool : ["x"] {
    marker = bool
}
assert(marker == "x", "the pre-declared binding receives the last element")
assert(type(bool).name != "intrinsic", "second loop also restores the namespace")

# The import's own surface still dispatches after both loops.
assert(bool.Probe() == "ok:bool", "restored import namespace dispatches")

<: "test_import_intrinsic_forloop_restore: PASS"
