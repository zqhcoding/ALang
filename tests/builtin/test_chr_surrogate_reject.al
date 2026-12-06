#!al
# chr() over the UTF-16 surrogate range (0xD800-0xDFFF) used to encode an
# invalid 3-byte sequence (strict decoders rejected it and ord() read back
# U+FFFD); it is a ValueError now.
<: chr(0xD800)
<: "unreachable"
