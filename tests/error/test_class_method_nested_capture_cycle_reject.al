#!al
# Two sibling nested functions inside a class method body that reference each
# other's names form the same closure ring a plain function body cannot hold
# (the compiler rejects that ring and names it). The ring check must cover
# method bodies too; a ring that compiles here retains every pair forever.

class Pair {
    function Build() {
        function A() {
            return B
        }
        function B() {
            return A
        }
        return A
    }
}

p = Pair()
a = p.Build()
println(a() != void)
