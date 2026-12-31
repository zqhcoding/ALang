# Benchmark: Micro - string equality compare hot loop (local vs constant)
# The discriminant idiom: a local string compared against a constant tag in
# a hot loop, compiled to the fused local-vs-const compare jump.
function bench_str_equal() {
    n = 1000000 : int
    s = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab"
    hits = 0 : int
    i = 0 : int
    while i < n {
        if s == "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab" {
            hits = hits + 1
        }
        i = i + 1
    }
    <: hits
}
bench_str_equal()
