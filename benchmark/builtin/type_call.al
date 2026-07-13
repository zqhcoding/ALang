# Benchmark: Builtin - type() call in hot loop
function bench_type_call() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        t1 = type(i)
        t2 = type("hello")
        t3 = type(3.14)
        if t1 == t2 {
            sum = sum + 1
        } else {
            sum = sum + 2
        }
        i = i + 1
    }
    <: sum
}
bench_type_call()
