#!al
# Consumer module B: imports cross_base via "../" and cross_a
# Tests dedup between different relative paths

import ../cross_base.Base

class Child(Base) {
    function childMethod() { return "child_method" }
}

import ../cross_a

function CallAIncrement() {
    cross_a.IncrementSeq()
}

function ReadA_SharedVal() {
    return cross_a.GetSharedVal()
}

function NewChildFromB() { return Child() }
