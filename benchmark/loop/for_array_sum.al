# Benchmark: Loop - for-array sum (validates T8 arr.len hoist)
function bench_for_array_sum() {
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
    n = 100000 : int
    total = 0 : int
    i = 0 : int
    while i < n {
        s = 0 : int
        for x : arr {
            s = s + x
        }
        total = total + s
        i = i + 1
    }
    <: total
}
bench_for_array_sum()
