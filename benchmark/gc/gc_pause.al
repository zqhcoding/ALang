# Benchmark: GC - pause pressure (cyclic garbage + many allocations)
class Node {
    val = 0
}

function bench_gc_pause() {
    n = 100000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        a = Node()
        b = Node()
        a.val = i
        b.val = i * 2
        a.peer = b
        b.peer = a
        sum = sum + a.val + b.val
        i = i + 1
    }
    <: sum
}
bench_gc_pause()
