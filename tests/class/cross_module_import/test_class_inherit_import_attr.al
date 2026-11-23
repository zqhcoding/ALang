# Bug repro: cross-module inheritance misresolves an imported symbol used
# as a class-attribute initializer.
#
# Intended behavior (SPEC 7.9.1, attribute-initializer inheritance): the
# parent initializer `pitch = K` evaluates under the parent module's
# semantics at subclass instantiation, so every subclass instance sees
# pitch == 42 (the constant imported by the parent unit).
#
# Observed behavior: instantiating a subclass defined in a different unit
# re-resolves the initializer's symbol offset against the SUBCLASS unit's
# global symbol table. Depending on the subclass unit's symbol count this
# either binds an unrelated foreign symbol (silent wrong type/value: the
# attribute becomes whatever object occupies that slot, e.g. a class or a
# function) or crashes with
#   [AL3001] IndexError: global symbol offset out of bounds: <n>
# when the offset exceeds the subclass unit's table.
#
# Trigger shape: parent class attribute initializer referencing an
# `import mod.Sym as Sym` symbol; subclass defined in another compile unit.
# Same-unit subclassing works; literal and container initializers work.
import class_inherit_import_attr_lib.Base as Base

class Sub(Base) {
}

s = Sub()
v = s.Get()
assert(type(v).name == "int", "expected int 42, got " + type(v).name)
assert(v == 42, "expected 42, got " + str(v))
<: "cross-module imported-symbol attribute initializer ok"
