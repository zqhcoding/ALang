#!al
# Guard: a function outside every class cannot read the private member of an
# instance, whatever receiver expression it uses. The rejection is a compile
# error, so the program never runs.
class Plain {
    _hidden = 7
}

function Touch(p : Plain) {
    return p._hidden
}
