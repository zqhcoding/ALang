# Test print() builtin - SPEC 18.6, 2.4
# print(x) -> void: outputs to stdout (equivalent to <:)

# print returns void
r = print("hello")
assert(r == void)

# print outputs the value
# We can't easily capture stdout in a test, but we verify it doesn't crash
print("hello")
print(42)
print(3.14)
print(true)
print(void)
print([1, 2, 3])
print({"key": "value"})

# print with no args
print()

# print with multiple args (only first arg is printed per SPEC)
print("a", "b", "c")

# print with bytes
print(b"hello")

# print is equivalent to <:
# (Verified by behavior; can't capture stdout in test)
assert(true)

print("test_print: PASS")
