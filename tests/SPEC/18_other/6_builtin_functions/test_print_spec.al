#!al
# SPEC §18.6: print() outputs ToString(x) to stdout, equivalent to <:
print("hello")
print(42)
print(3.14)
print(true)
print(void)
print([1, 2, 3])
print({"key": "value"})

# print returns void
r = print("test")
assert(r == void)

# print with no args
print()

# print with bytes
print(b"hello")
