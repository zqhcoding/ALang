#!al

# §9.8.1: bytes creation

b1 = bytes("你好")        # string -> bytes (UTF-8 encoding), 6 bytes
assert(b1.len == 6)
b2 = b"\xE8\xA6\x81"     # bytes literal (\xNN hex escape)
assert(b2 == bytes("要"))
b3 = b"hello"            # ASCII bytes literal
assert(b3.len == 5)
s4 = "你好"
b4 = s4.bytes()          # string method -> bytes
assert(b4 == b1)

# §9.8.2: bytes operations

b = bytes("你好")
assert(b.len == 6)                        # byte count
assert(b[0] == 228)                       # int, byte 0 = 0xE4
assert(b[0:3] == b"\xE4\xBD\xA0")         # bytes slice
assert(b.hex() == "e4bda0e5a5bd")         # lowercase hex
assert(b.decode() == "你好")               # UTF-8 decode, default replace
assert(str(b) == "你好")                   # str(b) == b.decode()

# bytes(x): string -> bytes, bytes -> bytes (same object)
bSame = bytes(b)
assert(bSame == b)

<: "PASS: §9.8 bytes\n"