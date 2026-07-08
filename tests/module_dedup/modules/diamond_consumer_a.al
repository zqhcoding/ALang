#!al
# Consumer A: imports Base by simple name for class inheritance
# Main imports diamond_base directly for base class operations

import diamond_base.Base

class DerivedA(Base) {
    function greet() { return "hello from A" }
}

function NewDerivedA() { return DerivedA() }
