#!al
# Positive companion to test_bytes_annotation.al: bytes annotations are
# enforced — bytes literals pass, mismatched initializers are rejected at
# compile time, and list[bytes] infers per-element types.
x : bytes = b"ab"
assert(x.len == 2)
l : list[bytes] = [b"x", b"yz"]
assert(l.len == 2)
assert(l[1][0] == 121)
<: "ok"
