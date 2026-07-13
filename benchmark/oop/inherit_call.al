# Benchmark: OOP - inheritance method call
class Base {
    function Foo() {
        return 1
    }
    function Bar() {
        return 2
    }
    function Baz() {
        return 3
    }
}

class Derived(Base) {
    function Foo() {
        return 10
    }
}

function bench_inherit_call() {
    d = Derived()
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + d.Foo() + d.Bar() + d.Baz()
        i = i + 1
    }
    <: sum
}
bench_inherit_call()
