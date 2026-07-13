# Benchmark: OOP - method dispatch hot loop
class Counter {
    count = 0
    function Inc() {
        this.count = this.count + 1
        return this.count
    }
    function Dec() {
        this.count = this.count - 1
        return this.count
    }
    function Get() {
        return this.count
    }
    function Reset() {
        this.count = 0
        return this.count
    }
}

function bench_method_dispatch() {
    c = Counter()
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + c.Inc() + c.Dec() + c.Get()
        i = i + 1
    }
    <: sum
}
bench_method_dispatch()
