#!al
# Consumer module A: imports cross_base by simple name

import cross_base

_sharedVal = ""

function IncrementSeq() {
    cross_base.IncrementSeq()
}

function SetSharedVal(val) {
    extern _sharedVal
    _sharedVal = val
}

function GetSharedVal() {
    extern _sharedVal
    return _sharedVal
}
