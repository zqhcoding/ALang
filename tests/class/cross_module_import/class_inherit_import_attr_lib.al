# Library for the cross-module class-attribute initializer repro.
#
# The class attribute `pitch` is initialized from an IMPORTED symbol (K,
# imported from the sibling constants module). Per the specification's
# inheritance rules (attribute initializers carry across modules and
# evaluate under the parent module's semantics at subclass instantiation),
# a subclass defined in another unit must see pitch == 42.
import class_inherit_import_attr_const.K as K

class Base {
    pitch = K

    function Get() {
        return pitch
    }
}
