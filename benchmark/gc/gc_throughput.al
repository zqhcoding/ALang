# Benchmark: GC - throughput (allocate many short-lived objects)
class Node {
    val = 0
}

function bench_gc_throughput() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        node = Node()
        node.val = i
        sum = sum + node.val
        i = i + 1
    }
    <: sum
}
bench_gc_throughput()
