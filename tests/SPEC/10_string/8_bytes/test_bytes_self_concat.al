#!al

# SPEC 10.8.2 bytes operations: self-referential reassignment where the
# assignment target is also the left operand (`buf = buf + chunk` and the
# compound `buf += chunk`) must evaluate the right-hand side with the
# target's current bytes value intact and assign the result. Repro for
# reviews/issues/issue_284: the VM's self-assignment path stages the
# target slot through a string conversion, so the binop sees str + bytes
# and throws "unsupported types for binary operation[+]".
#
# RED until the fix. Exact observed failure (release build, macOS arm64):
#   TypeError: unsupported types for binary operation[+]: {<0x8a glyph>, xy}
#   at `buf = buf + chunk` where buf holds bytes (len 2) and chunk is bytes
#   Note the fresh-target form `c = buf + chunk` on the very same values
#   works, and str self-concat (`s = s + t`) works everywhere.

buf = b"\x8a\x02"
chunk = b"xy"

# fresh-target concat on the same pair: the baseline that must keep working
c = buf + chunk
assert(c == b"\x8a\x02xy", "fresh-target bytes concat")

# self-referential reassignment: the failing shape
buf = buf + chunk
assert(buf == b"\x8a\x02xy",
       %"self-reassign bytes concat: got len={buf.len} hex={buf.hex()}")

# compound form accumulates the same way
buf += chunk
assert(buf == b"\x8a\x02xyxy", "compound bytes concat")

# str self-concat stays intact (the staging path must not regress it)
s = "a"
s = s + "b"
assert(s == "ab", "str self-reassign concat")

print("test_bytes_self_concat: all assertions passed")
