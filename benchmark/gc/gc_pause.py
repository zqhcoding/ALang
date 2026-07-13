# Benchmark: GC - pause pressure (cyclic garbage simulation)
class Node:
    def __init__(self):
        self.val = 0
        self.peer = None

def bench_gc_pause():
    n = 100000
    sum = 0
    i = 0
    while i < n:
        a = Node()
        b = Node()
        a.val = i
        b.val = i * 2
        a.peer = b
        b.peer = a
        sum += a.val + b.val
        i += 1
    print(sum)

bench_gc_pause()
