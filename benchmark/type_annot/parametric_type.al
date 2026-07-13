# Benchmark: Type annotation - parametric type annotation
function ProcessList(items : list[int]) : int {
    sum = 0 : int
    for x : items {
        sum = sum + x
    }
    return sum
}

function bench_parametric_type() {
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + ProcessList(arr)
        i = i + 1
    }
    <: sum
}
bench_parametric_type()
