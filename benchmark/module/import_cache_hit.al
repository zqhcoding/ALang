# Benchmark: Module - cross-module function call overhead (cache hit)
# Helper module file: bench_module_lib.al (in same dir)
import bench_module_lib

function bench_import_cache_hit() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + bench_module_lib.Add(i, i + 1)
        sum = sum + bench_module_lib.Multiply(i, 2)
        i = i + 1
    }
    <: sum
}
bench_import_cache_hit()
