# Benchmark: Data structure - list append and pop
function bench_list_append_pop() {
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        arr = []
        j = 0 : int
        while j < 100 {
            arr.append(j)
            j = j + 1
        }
        while arr.len > 0 {
            sum = sum + arr.pop()
        }
        i = i + 1
    }
    <: sum
}
bench_list_append_pop()
