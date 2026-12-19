#!al
# Guard: bytes.decode and codec.decode must share the UTF-8 validation table.
# The builtin bytes.decode used to pass F5/F6-led overlong sequences through
# unchanged while codec.decode replaced each invalid byte with U+FFFD.
import codec

passedThrough = ""
try {
    s = b"\xF5\x80\x80\x80".decode("utf-8")
    if s.len == 4 && s != chr(0xFFFD) + chr(0xFFFD) + chr(0xFFFD) + chr(0xFFFD) {
        passedThrough = "len=" + str(s.len)
    }
} catch e {
    passedThrough = ""
}
assert(passedThrough == "", "bytes.decode passed an overlong sequence through: " + passedThrough)
s2 = codec.decode(b"\xF5\x80\x80\x80", "utf-8")
assert(s2.len == 4, "codec.decode control broke: " + str(s2.len))
println("PASS bytes decode utf8 table parity")
