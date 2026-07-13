# Benchmark: OOP - multiple inheritance MRO call
class A:
    def common(self):
        return 1
    def onlyA(self):
        return 10

class B:
    def common(self):
        return 2
    def onlyB(self):
        return 20

class C(A, B):
    def ownMethod(self):
        return 100

def bench_mro_call():
    c = C()
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += c.common() + c.onlyA() + c.onlyB() + c.ownMethod()
        i += 1
    print(sum)

bench_mro_call()
