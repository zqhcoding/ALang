#!al
# Shared base for diamond dedup test

_count = 0

class Base {
    function greet() { return "hello" }
}

function InitCount() {
    extern _count
    _count = 0
}

function GetCount() {
    extern _count
    return _count
}

function IncrementCount() {
    extern _count
    _count = _count + 1
}
