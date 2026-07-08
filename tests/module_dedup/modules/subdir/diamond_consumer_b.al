#!al
# Consumer B: imports Base via "../" different relative path
# to trigger dedup mechanism for class inheritance

import ../diamond_base.Base

class DerivedB(Base) {
    function greet() { return "hello from B" }
}

function NewDerivedB() { return DerivedB() }
