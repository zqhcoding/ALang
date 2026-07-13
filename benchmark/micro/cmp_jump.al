# Benchmark: Micro - compare and conditional jump hot loop
function bench_cmp_jump() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        if i % 2 == 0 {
            sum = sum + 1
        } else {
            if i % 3 == 0 {
                sum = sum + 2
            } else {
                sum = sum + 3
            }
        }
        i = i + 1
    }
    <: sum
}
bench_cmp_jump()
