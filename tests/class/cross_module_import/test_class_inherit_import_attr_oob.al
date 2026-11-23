# Guard: cross-module inherited attribute initializer must evaluate under the
# parent module's semantics regardless of the subclass unit's symbol-table
# size. The parent unit's initializer symbol offset (padded globals before
# the import) exceeds this unit's module symbol count; the old copied-segment
# path re-resolved that offset against this unit and crashed with
# [AL3001] IndexError: global symbol offset out of bounds. The inherited-init
# marker path runs the segment in the parent unit, so every subclass
# instance sees pitch == 42.
import class_inherit_import_attr_oob_lib.Base as Base

class Sub(Base) {
}

s = Sub()
v = s.Get()
assert(type(v).name == "int", "expected int 42, got " + type(v).name)
assert(v == 42, "expected 42, got " + str(v))
<: "cross-module imported-symbol attribute initializer (oob shape) ok"
