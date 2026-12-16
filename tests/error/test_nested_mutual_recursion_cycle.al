#!al
# Two sibling nested functions referencing each other's names form a closure
# ring that rc reclamation can never free (functions cannot be weakly
# referenced). The compiler rejects it and names the ring.

function MakePair() {
    function A(n) {
        if n <= 0 {
            return 0
        }
        return B(n - 1)
    }
    function B(n) {
        if n <= 0 {
            return 0
        }
        return A(n - 1)
    }
    return A
}
