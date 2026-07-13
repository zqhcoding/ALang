# Benchmark: Data structure - dict get/set
function bench_dict_get_set() {
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        d = {}
        j = 0 : int
        while j < 100 {
            d[j] = j * 2
            j = j + 1
        }
        j = 0 : int
        while j < 100 {
            sum = sum + d[j]
            j = j + 1
        }
        i = i + 1
    }
    <: sum
}
bench_dict_get_set()
