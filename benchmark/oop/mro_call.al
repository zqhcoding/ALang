# Benchmark: OOP - multiple inheritance MRO call
class A {
    function Common() {
        return 1
    }
    function OnlyA() {
        return 10
    }
}

class B {
    function Common() {
        return 2
    }
    function OnlyB() {
        return 20
    }
}

class C(A, B) {
    function OwnMethod() {
        return 100
    }
}

function bench_mro_call() {
    c = C()
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + c.Common() + c.OnlyA() + c.OnlyB() + c.OwnMethod()
        i = i + 1
    }
    <: sum
}
bench_mro_call()
