#!al
# Guard: a compiled attr store whose receiver fails the helper's checks must
# not drop or misdirect the write. Two failure modes are checked in the
# helper: an out-of-range flat index (status 1) and a receiver of a
# different class than the one recorded (status 2 - a divergent
# multiple-inheritance layout would redirect the write to whatever attr sits
# at the recorded index in the receiver's layout). Both route to the redo:
# the operands are re-armed on the interpreter stack and the store
# instruction re-executes at its own pc with the interpreter's layout remap.
# The shape below re-enters a trace recorded on Base with a Kid receiver
# (Kid inherits Run and adds attributes through a second parent).
class Base {
    b = 0
    x = 0
    function Run(n) {
        i = 0
        while i < n {
            self.b = i
            i += 1
        }
        return i
    }
}
class Side {
    q = 0
}
class Kid(Base, Side) {
    w = 0
}

a = Base()
r1 = a.Run(3000)
assert(r1 == 3000, %"Base.Run returned {r1}, want 3000")
assert(a.b == 2999, %"Base.b = {a.b}, want 2999")

k = Kid()
k.q = 7
r2 = k.Run(3000)
assert(r2 == 3000, %"Kid.Run returned {r2}, want 3000")
# Every store through the Kid receiver fails the class check (the trace was
# recorded on Base) and replays interpreted, which applies the layout remap:
# b lands on b, and the Side attribute set before the loop survives.
assert(k.b == 2999, %"Kid.b = {k.b}, want 2999")
assert(k.q == 7, %"Kid.q = {k.q}, want 7")
assert(k.x == 0, %"Kid.x = {k.x}, want 0")

<: "PASS: jit failed attr stores replay through the interpreter"
