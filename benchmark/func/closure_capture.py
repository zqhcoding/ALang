# Benchmark: Function - closure capture and invocation
def make_adder(n):
    def adder(x):
        return x + n
    return adder

def bench_closure_capture():
    add5 = make_adder(5)
    add10 = make_adder(10)
    add20 = make_adder(20)
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += add5(i) + add10(i) + add20(i)
        i += 1
    print(sum)

bench_closure_capture()
