#!al
# Codepoint-based string semantics (Python 3 model)
# Covers: s.len counts codepoints, s[i] returns complete char,
#         s[start:end:step] uses codepoint indices, s[::-1] reverses by char,
#         s.find()/s.rfind() return codepoint indices, s.byteLen/s.byte()/s.bytes(),
#         bytes type, b"..." literal, b.decode()/b.hex()

# ===== s.len counts codepoints, not bytes =====
s = "你好"
assert(s.len == 2)
asciiStr = "hello"
assert(asciiStr.len == 5)
assert(asciiStr.byteLen == 5)
assert(s.len == 2)
assert(s.byteLen == 6)

# ===== s[i] returns complete char at codepoint index =====
assert(s[0] == "你")
assert(s[1] == "好")
assert(s[-1] == "好")
assert(s[0].len == 1)
assert(s[1].len == 1)

# Emoji (4-byte UTF-8) is a single codepoint
emoji = chr(128512)
assert(emoji.len == 1)
assert(emoji.byteLen == 4)
assert(emoji[0] == emoji)

# ===== s.char(i) is equivalent to s[i] =====
assert(s.char(0) == s[0])
assert(s.char(-1) == s[-1])

# ===== s.byte(i) / s.bytes() byte-level access =====
assert(s.byte(0) == 228)
assert(s.byte(1) == 189)
assert(s.byte(2) == 160)
errByte = false
try {
    s.byte(100)
} catch e {
    errByte = true
}
assert(errByte)

b = s.bytes()
assert(type(b).name == "bytes")
assert(b.len == 6)
assert(b.decode() == s)
assert(b == bytes(s))

# ===== s[i] on mixed ASCII+CJK string =====
mixed = "a你好b"
assert(mixed.len == 4)
assert(mixed[0] == "a")
assert(mixed[1] == "你")
assert(mixed[2] == "好")
assert(mixed[3] == "b")
assert(mixed.find("b") == 3)

# ===== Slicing uses codepoint indices =====
s2 = "你好世界"
assert(s2[0:2] == "你好")
assert(s2[1:] == "好世界")
assert(s2[:2] == "你好")
assert(s2.slice(0, 2) == "你好")
assert(s2.slice(1, 3) == "好世")

# ===== Reverse slice by char =====
assert(s2[::-1] == "界世好你")
assert(s2[::-1].len == 4)
helloStr = "hello"
assert(helloStr[::-1] == "olleh")

# ===== s.find / s.rfind return codepoint indices =====
f = "要分析要分"
assert(f.find("要") == 0)
assert(f.find("分") == 1)
assert(f.find("要", 1) == 3)
assert(f.rfind("要") == 3)
assert(f.find("xyz") == -1)

# literal receiver avoided (parser limitation)
litStr = "a你好b"
assert(litStr.find("好") == 2)

# ===== Iteration over codepoints =====
it = "要分析"
assert(it[0] == "要")
assert(it[2] == "析")

# ===== split("") by char =====
s3 = "你好"
chars = s3.split("")
assert(chars.len == 2)
assert(chars[0] == "你")
assert(chars[1] == "好")

# ===== reverse() by char =====
s4 = "你好"
assert(s4.reverse() == "好你")

# ===== for-loop over string iterates codepoints =====
cnt = 0
for ch : "要分析" {
    cnt = cnt + 1
}
assert(cnt == 3)

# ===== bytes literal and operations =====
bLit = b"hello"
assert(type(bLit).name == "bytes")
assert(bLit.len == 5)
assert(bLit.decode() == "hello")
assert(bLit[0] == 104)

# bytes with \xNN hex escapes (raw bytes)
bHex = b"\x41\x00\x42"
assert(bHex.len == 3)
assert(bHex[0] == 65)
assert(bHex[1] == 0)
assert(bHex[2] == 66)
assert(bHex.hex() == "410042")

# bytes slice returns bytes
assert(bLit[0:2] == b"he")

<: "PASS: codepoint string + bytes tests\n"
