# Benchmark: OOP - class instantiation
class Point:
    def __init__(self):
        self.x = 0
        self.y = 0
    def init(self, x, y):
        self.x = x
        self.y = y
    def getX(self):
        return self.x
    def getY(self):
        return self.y

def bench_class_instantiate():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        p = Point()
        p.init(i, i + 1)
        sum += p.getX() + p.getY()
        i += 1
    print(sum)

bench_class_instantiate()
