# Benchmark: Data structure - list index access
function bench_list_index() {
    arr = []
    i = 0 : int
    while i < 1000 {
        arr.append(i)
        i = i + 1
    }
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        j = 0 : int
        while j < 1000 {
            sum = sum + arr[j]
            j = j + 1
        }
        i = i + 1
    }
    <: sum
}
bench_list_index()
