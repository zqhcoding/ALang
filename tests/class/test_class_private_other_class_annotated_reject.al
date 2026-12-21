#!al
# Guard: a receiver annotated with a class that the compiling method
# provably does not belong to is rejected at compile time. The static class
# is known here, so the private access is reported before the program runs.
class Plain {
    _hidden = 7
}

class Reader {
    method Read(p : Plain) {
        return p._hidden
    }
}
