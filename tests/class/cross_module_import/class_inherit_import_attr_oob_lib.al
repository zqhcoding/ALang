# Library for the out-of-bounds-mode guard: the pads before the import place
# the imported constant's module-symbol offset high in THIS unit, so a
# subclass unit with a small symbol table used to misresolve (or index out of
# bounds) when the initializer segment was copied verbatim into it. The
# inherited-init marker path evaluates the segment under this module's
# context instead, so the offset is always interpreted here.
PAD_LIB_A = 10
PAD_LIB_B = 11
import class_inherit_import_attr_oob_const.K as K

class Base {
    pitch = K

    function Get() {
        return pitch
    }
}
