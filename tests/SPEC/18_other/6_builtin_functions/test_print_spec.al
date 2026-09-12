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

# print does not support keyword arguments (SPEC §18.6: signature is (...any) -> void).
# This is rejected at COMPILE time ("intrinsic function 'print' does not support
# keyword arguments"), so it cannot be asserted with in-process try/catch here —
# a file containing print("a", "b", sep="-") fails to compile entirely.
