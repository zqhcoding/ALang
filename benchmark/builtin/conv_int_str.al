# Benchmark: Builtin - int<->str conversion
function bench_conv_int_str() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        s = str(i)
        v = s.len
        sum = sum + v
        i = i + 1
    }
    <: sum
}
bench_conv_int_str()
