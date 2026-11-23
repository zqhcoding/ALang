# Middle library for the all-cross-module chain guard: this unit itself
# inherits the non-literal initializer from a cross-module base, and the
# entry unit inherits from this class (cross-module again).
import class_inherit_import_attr_lib.Base as Base

class MidLib(Base) {
}
