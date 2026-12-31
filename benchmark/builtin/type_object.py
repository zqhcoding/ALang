# Benchmark: Builtin - type() on a user-class instance plus name compare
class Cell:
    pass


def bench_type_object():
    n = 1000000
    obj = Cell()
    hits = 0
    for i in range(n):
        t = type(obj)
        if t.__name__ == "Cell":
            hits += 1
    print(hits)


bench_type_object()
