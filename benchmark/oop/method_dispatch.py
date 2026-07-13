# Benchmark: OOP - method dispatch hot loop
class Counter:
    def __init__(self):
        self.count = 0
    def inc(self):
        self.count += 1
        return self.count
    def dec(self):
        self.count -= 1
        return self.count
    def get(self):
        return self.count
    def reset(self):
        self.count = 0
        return self.count

def bench_method_dispatch():
    c = Counter()
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += c.inc()
        sum += c.dec()
        sum += c.get()
        i += 1
    print(sum)

bench_method_dispatch()
