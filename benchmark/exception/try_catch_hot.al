# Benchmark: Exception - try/catch in hot loop
function RiskyCompute(n) {
    if n % 100 == 0 {
        throw "divisible by 100"
    }
    return n * 2
}

function bench_try_catch_hot() {
    n = 1000000 : int
    sum = 0 : int
    i = 1 : int
    while i < n {
        try {
            sum = sum + RiskyCompute(i)
        } catch e {
            sum = sum + 1
        }
        i = i + 1
    }
    <: sum
}
bench_try_catch_hot()
