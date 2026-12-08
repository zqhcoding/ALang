#!al
# Guard: compiled attr loads carry the recorded receiver class and re-check
# it at replay. A trace recorded on one class must not read a different
# class's attr through the recorded flat index: with multiple inheritance the
# child layout diverges (Flipper's attrs take the low indexes), so the same
# bytecode replayed on a child receiver would redirect the read to a foreign
# attr slot. The flip slot below holds an int (q = 100) with the same value
# tag as x, so only the class check catches it - the old value-tag-only
# validation let the wrong slot's contents through.
# Replay outcome: the class guard side-exits to the interpreter, whose name
# remap reads the right slot; the divergent-layout shape then stays
# interpreted by the record-time remap check. Both receivers sum to the same
# value.

class Base {
    x = 3
    y = 4
    function SumX() {
        i = 0 : int
        s = 0 : int
        while i < 2000 {
            s = s + this.x
            i = i + 1
        }
        return s
    }
}

class Flipper {
    q = 100
}

class Child(Flipper, Base) {
}

rb = Base().SumX()
assert(rb == 6000, %"Base SumX {rb}, want 6000")
rc = Child().SumX()
assert(rc == 6000, %"Child SumX {rc}, want 6000 (a foreign-slot read yields 200000)")
assert(Child().x == 3, "child x reads through the name remap")
assert(Child().q == 100, "child q reads its own slot")
assert(Child().y == 4, "child y reads its own slot")

# Same-attr-name single inheritance stays correct (layouts agree).
class ChildSame(Base) {
}
rs = ChildSame().SumX()
assert(rs == 6000, %"ChildSame SumX {rs}, want 6000")
assert(ChildSame().x == 3, "same-layout child x reads directly")

<: "PASS: jit attr load replays re-check the recorded receiver class"
