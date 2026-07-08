#!al
# Consumer module: imports class_inheritance_base via "../" relative path
# This is intentionally different from the path used in the main test
# to test file-path dedup.

import ../class_inheritance_base.Base

class Child(Base) {
    function childOnly() { return "child" }
}

function NewChild() { return Child() }
function CallFooFromChild() {
    c = Child()
    return c.foo()
}
function CallBarFromChild() {
    c = Child()
    return c.bar()
}
function CallChildOnly() {
    c = Child()
    return c.childOnly()
}
