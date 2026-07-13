# Benchmark: Function - local recursion (sum of digits)
function SumDigits(n) {
    if n == 0 {
        return 0
    }
    return (n % 10) + SumDigits(int(n / 10))
}

function bench_recursive_local() {
    n = 1000000 : int
    sum = 0 : int
    i = 1 : int
    while i < n {
        sum = sum + SumDigits(i)
        i = i + 1
    }
    <: sum
}
bench_recursive_local()
