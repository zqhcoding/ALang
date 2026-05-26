# Test: String slice syntax [start:end]
# Covers: [:], [start:], [:end], [start:end], negative indices, out-of-bounds

# ===== Basic slice syntax =====
s = "hello world"

# Full slice (same string)
<: s[:]       # "hello world"
assert(s[:] == "hello world")

# Slice from start to position
<: s[:5]      # "hello"
assert(s[:5] == "hello")
<: s[:6]      # "hello "
assert(s[:6] == "hello ")

# Slice from position to end
<: s[6:]      # "world"
assert(s[6:] == "world")
<: s[5:]      # " world"
assert(s[5:] == " world")

# Slice with both start and end
<: s[0:5]     # "hello"
assert(s[0:5] == "hello")
<: s[6:11]    # "world"
assert(s[6:11] == "world")
<: s[1:4]     # "ell"
assert(s[1:4] == "ell")

# ===== Negative indices =====
<: s[-5:]     # "world"
assert(s[-5:] == "world")
<: s[:-5]     # "hello "
assert(s[:-5] == "hello ")
<: s[-6:-1]   # " worl"
assert(s[-6:-1] == " worl")

# ===== Empty / edge cases =====
<: s[5:5]     # ""
assert(s[5:5] == "")
<: s[11:]     # ""
assert(s[11:] == "")

# ===== Short strings =====
s2 = "abc"
<: s2[:]      # "abc"
assert(s2[:] == "abc")
<: s2[1:]     # "bc"
assert(s2[1:] == "bc")
<: s2[:2]     # "ab"
assert(s2[:2] == "ab")
<: s2[1:2]    # "b"
assert(s2[1:2] == "b")

# ===== Empty string =====
e = ""
<: e[:]       # ""
assert(e[:] == "")

# ===== Slice with variables =====
start = 2
end = 7
<: s[start:end]  # "llo w"
assert(s[start:end] == "llo w")

# ===== List slicing =====
arr = [10, 20, 30, 40, 50]
<: arr[:]    # [10, 20, 30, 40, 50]
<: arr[1:]   # [20, 30, 40, 50]
<: arr[:3]   # [10, 20, 30]
<: arr[1:4]  # [20, 30, 40]

<: arr.len   # 5
assert(arr.len == 5)

