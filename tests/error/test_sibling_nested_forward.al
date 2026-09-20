#!al
# A nested class method cannot instantiate a SIBLING nested class defined
# later in the same class body: the sibling is still being compiled, so the
# compiler rejects the forward reference with a guiding error instead of a
# misleading "(max: 0)" arity failure.
class Outer {
    class First {
        function Make() {
            return Second(1)
        }
    }
    class Second {
        v = 1
    }
}
