#!al
# Guard: codec also carries the two byte encodings base64 and hex. Their
# argument order puts the name first: encode takes bytes and returns text,
# decode takes text and returns bytes.
import codec

# Round trips for every remainder length.
samples = [b"", b"a", b"ab", b"abc", b"abcd", b"abcde", b"Hello, world!", b"\x00\xff\x10\x80"]
for raw : samples {
    assert(codec.decode("base64", codec.encode("base64", raw)).hex() == raw.hex(), "base64 round trip of " + raw.hex())
    assert(codec.decode("hex", codec.encode("hex", raw)).hex() == raw.hex(), "hex round trip of " + raw.hex())
}

# Published base64 values, including the two padding shapes.
assert(codec.encode("base64", b"") == "", "empty input")
assert(codec.encode("base64", b"f") == "Zg==", "one trailing byte")
assert(codec.encode("base64", b"fo") == "Zm8=", "two trailing bytes")
assert(codec.encode("base64", b"foo") == "Zm9v", "three bytes")
assert(codec.encode("base64", b"foob") == "Zm9vYg==", "four bytes")
assert(codec.encode("base64", b"fooba") == "Zm9vYmE=", "five bytes")
assert(codec.encode("base64", b"foobar") == "Zm9vYmFy", "six bytes")
assert(codec.decode("base64", "Zm9vYmFy").hex() == "666f6f626172", "decode a full group")

# hex agrees with the bytes method.
assert(codec.encode("hex", b"\x00\x0f\xff") == "000fff", "hex is lowercase")
assert(codec.encode("hex", b"abc") == b"abc".hex(), "hex matches bytes.hex()")
assert(codec.decode("hex", "616263").hex() == "616263", "decode lower case")
assert(codec.decode("hex", "61A2cC").hex() == "61a2cc", "decode upper case and mixed case")

# Whitespace inside base64 text is ignored.
assert(codec.decode("base64", "Zm9v\nYmFy").hex() == "666f6f626172", "newline inside base64")

# The names are listed next to the character sets.
names = codec.names()
assert(names.contains("base64") && names.contains("hex"), "names lists the byte encodings")

# Invalid input raises ValueError.
function DecodeFails(name, text) {
    try {
        codec.decode(name, text)
    } catch e : ValueError {
        return true
    }
    return false
}
assert(DecodeFails("base64", "Zm9v*"), "a character outside the alphabet")
assert(DecodeFails("base64", "Zm9"), "a one-digit group at the end")
assert(DecodeFails("base64", "Zm9vY"), "missing padding after three digits")
assert(DecodeFails("base64", "Z==="), "padding right after one digit")
assert(DecodeFails("base64", "Zm9vYg=A"), "data after the padding")
assert(DecodeFails("hex", "abc"), "an odd number of hex digits")
assert(DecodeFails("hex", "zz"), "a non-hex digit")

# A character-set name keeps its original argument order.
assert(codec.decode(b"abc", "utf-8") == "abc", "character-set decode is unchanged")
assert(codec.encode("abc", "utf-8").hex() == "616263", "character-set encode is unchanged")

<: "PASS codec byte encodings"
