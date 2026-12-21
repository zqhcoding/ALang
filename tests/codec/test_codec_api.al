#!al
# Codec module: API surface contract. names() lists the supported
# encodings; wrong argument types raise TypeError; unknown encoding
# names raise ValueError.

import codec

# -- 1. names() -----------------------------------------------------------------
ns = codec.names()
assert(ns.len == 7 && ns[0] == "utf-8" && ns[1] == "utf-16le" &&
    ns[2] == "utf-16be" && ns[3] == "latin-1" && ns[4] == "gb18030" &&
    ns[5] == "base64" && ns[6] == "hex",
    "names() lists the supported encodings in order, byte encodings last")

# -- 2. type errors ----------------------------------------------------------------
threw = ""
try {
    codec.decode("not bytes", "utf-8")
} catch e : TypeError {
    threw = "TypeError"
}
assert(threw == "TypeError", "decode(str, ...) raises TypeError")

threw = ""
try {
    codec.encode(b"bytes", "utf-8")
} catch e : TypeError {
    threw = "TypeError"
}
assert(threw == "TypeError", "encode(bytes, ...) raises TypeError")

threw = ""
try {
    codec.decode(b"x", 42)
} catch e : TypeError {
    threw = "TypeError"
}
assert(threw == "TypeError", "decode with non-str name raises TypeError")

# -- 3. unknown encodings --------------------------------------------------------------
threw = ""
try {
    codec.decode(b"x", "latin9")
} catch e : ValueError {
    threw = "ValueError"
}
assert(threw == "ValueError", "decode with unknown name raises ValueError")

threw = ""
try {
    codec.encode("x", "ascii")
} catch e : ValueError {
    threw = "ValueError"
}
assert(threw == "ValueError", "encode with unknown name raises ValueError")

# -- 4. empty inputs ---------------------------------------------------------------------
assert(codec.decode(b"", "utf-8") == "", "decode of empty bytes")
assert(codec.encode("", "gb18030").len == 0, "encode of empty string")

print("test_codec_api: all assertions passed")
