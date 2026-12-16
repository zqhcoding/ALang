#!al
# A three-member nested chain that closes back (A captures B's binding, B
# captures C's, C captures A's) is the same unbreakable closure ring; the
# compiler's cycle check covers deeper chains, not just sibling pairs.

function Outer() {
    function A() {
        return B()
    }
    function B() {
        return C()
    }
    function C() {
        return A()
    }
    return A
}
