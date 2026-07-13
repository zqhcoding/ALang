# Benchmark: Data structure - set membership test
function bench_set_member() {
    s = {}
    i = 0 : int
    while i < 1000 {
        s[i] = true
        i = i + 1
    }
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        j = 0 : int
        while j < 1000 {
            if s.contains(j) {
                sum = sum + 1
            }
            j = j + 1
        }
        i = i + 1
    }
    <: sum
}
bench_set_member()
