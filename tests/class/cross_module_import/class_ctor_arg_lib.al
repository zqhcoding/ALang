# Target class for the constructor-argument misparse repro
# (test_class_ctor_arg_class_call.al). Constructed cross-module with
# positional arguments bound to its private attributes.

import class_ctor_arg_style_lib.S as S

class B {
    _x = void
    _y = void
    _s = void
    _o = void
    _c = {}

    function GetX() {
        return this._x
    }

    function GetS() {
        return this._s
    }
}

# Control: constructing B inside its own module with a class-construction
# argument works.
function MakeB(x, y, o) {
    return B(x, y, S(), o)
}
