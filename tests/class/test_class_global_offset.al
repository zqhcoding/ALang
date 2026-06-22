# Reproduction test: class definition causes "global symbol offset out of bounds"
# when module-level wrapper functions call class instance methods.
# This bug occurs when a module has many global symbols and then defines a class,
# causing the symbol table offset to exceed bounds.

import json
import fs
import os

# Multiple module-level functions (build up symbol table)
function HelperA() { return 1 }
function HelperB() { return 2 }
function HelperC() { return 3 }
function HelperD() { return 4 }
function HelperE() { return 5 }
function HelperF() { return 6 }
function HelperG() { return 7 }
function HelperH() { return 8 }
function HelperI() { return 9 }
function HelperJ() { return 10 }

_CONST_A = "a"
_CONST_B = "b"
_CONST_C = "c"

class BigClass {
    val = 0
    method Get() { return val }
    method Set(v) { val = v }
}

_inst = BigClass()

function WrapperGet() {
    extern _inst
    return _inst.Get()
}

function WrapperSet(v) {
    extern _inst
    _inst.Set(v)
}

r = WrapperSet(42)
r2 = WrapperGet()
assert(r2 == 42, "wrapper should return class value")

<: "global offset test passed"
