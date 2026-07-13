# Benchmark: Slice - array copy via slicing
function bench_slice_copy() {
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        s = arr[0:10]
        sum = sum + s.len
        i = i + 1
    }
    <: sum
}
bench_slice_copy()
