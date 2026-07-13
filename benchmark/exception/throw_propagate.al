# Benchmark: Exception - throw propagation through call stack
function Level3(n) {
    if n < 0 {
        throw "negative"
    }
    return n
}

function Level2(n) {
    return Level3(n) * 2
}

function Level1(n) {
    return Level2(n) + 1
}

function bench_throw_propagate() {
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        try {
            sum = sum + Level1(i)
            sum = sum + Level1(-1)
        } catch e {
            sum = sum + 1
        }
        i = i + 1
    }
    <: sum
}
bench_throw_propagate()
