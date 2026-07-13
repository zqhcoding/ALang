# Benchmark: Micro - string truthiness in conditionals (validates T4 O(1) optimization)
function bench_str_truth() {
    n = 1000000 : int
    s = "hello world this is a non-empty test string"
    count = 0 : int
    i = 0 : int
    while i < n {
        if s {
            count = count + 1
        }
        i = i + 1
    }
    <: count
}
bench_str_truth()
