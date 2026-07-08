#!al
# Shared base for cross-consumer import test

_seq = 0

class Base {
    function baseMethod() { return "base_method" }
}

function GetSeq() {
    extern _seq
    return _seq
}

function IncrementSeq() {
    extern _seq
    _seq = _seq + 1
}
