# Benchmark: Format - string interpolation with %""...""
function bench_fstr_interpolate() {
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        s = %"val={i}, dbl={i*2}, half={int(i/2)}"
        sum = sum + s.len
        i = i + 1
    }
    <: sum
}
bench_fstr_interpolate()
