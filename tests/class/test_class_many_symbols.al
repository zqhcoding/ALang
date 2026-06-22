import json
import fs
import os

function F1() { return os.getEnv("HOME") }
function F2() { return 2 }
function F3() { return 3 }
function F4() { return 4 }
function F5() { return 5 }
function F6() { return 6 }
function F7() { return 7 }
function F8() { return 8 }
function F9() { return 9 }
function F10() { return 10 }
function F11() { return 11 }
function F12() { return 12 }
function F13() { return 13 }
function F14() { return 14 }
function F15() { return 15 }
function F16() { return 16 }
function F17() { return 17 }
function F18() { return 18 }
function F19() { return 19 }
function F20() { return 20 }

_C1 = "c1"
_C2 = "c2"
_C3 = "c3"
_C4 = "c4"
_C5 = "c5"
_C6 = "c6"
_C7 = "c7"
_C8 = "c8"
_C9 = "c9"
_C10 = "c10"
_C11 = "c11"
_C12 = "c12"
_C13 = "c13"
_C14 = "c14"
_C15 = "c15"
_C16 = "c16"
_C17 = "c17"
_C18 = "c18"
_C19 = "c19"
_C20 = "c20"

class BigClass {
    cache = {}
    loaded = false
    method Get() {
        if loaded { return cache }
        h = F1()
        cache = {"home": h}
        loaded = true
        return cache
    }
    method M2() { return _C1 }
    method M3() { return F2() }
    method M4() { return _C2 }
    method M5() { return F3() }
    method M6() { return _C4 }
    method M7() { return F5() }
    method M8() { return _C6 }
    method M9() { return _C7 }
}

_bc = BigClass()

function W1() {
    extern _bc
    return _bc.Get()
}
function W2() {
    extern _bc
    return _bc.M2()
}
function W3() {
    extern _bc
    return _bc.M3()
}

r = W1()
<: "home = " + str(r["home"])
