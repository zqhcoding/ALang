# Benchmark: OOP - inheritance method call
class Base:
    def foo(self):
        return 1
    def bar(self):
        return 2
    def baz(self):
        return 3

class Derived(Base):
    def foo(self):
        return 10

def bench_inherit_call():
    d = Derived()
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += d.foo() + d.bar() + d.baz()
        i += 1
    print(sum)

bench_inherit_call()
