# Benchmark: GC - throughput
class Node:
    def __init__(self):
        self.val = 0
        self.next = None

def bench_gc_throughput():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        node = Node()
        node.val = i
        sum += node.val
        i += 1
    print(sum)

bench_gc_throughput()
