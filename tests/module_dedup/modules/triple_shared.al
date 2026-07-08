#!al
# Shared module for triple-path dedup test

_val = 0

class SharedObj {
    function identify() { return "triple_shared" }
}

function Reset() {
    extern _val
    _val = 0
}

function Inc() {
    extern _val
    _val = _val + 1
}

function GetVal() {
    extern _val
    return _val
}

function MakeObj() { return SharedObj() }
