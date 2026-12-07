# Cross-module inheritance loses a default during same-class construction.
# Observed: initializer must provide value for attribute '_parent'.
# Expected: construction succeeds and the assertion passes.
import recursive_default_base.Base as Base

class Derived(Base) {
    function Child() {
        return Derived()
    }
}

assert(type(Derived().Child()).name == "Derived")
