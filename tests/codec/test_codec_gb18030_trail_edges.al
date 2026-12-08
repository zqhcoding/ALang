#!al
# Guard: codec trail-byte and name-dispatch edges. gb18030 trail gaps
# (0x3A-0x3F, 0x7F) decode as U+FFFD with the trail byte reprocessed as an
# ASCII byte, truncated four-byte forms at buffer end replace per position
# and reprocess the remaining bytes, an invalid fourth byte splits into two
# replacements, encoding names dispatch exact-match case-sensitively (only
# utf-8, utf8, utf-16le, utf-16be, latin-1, gb18030), utf-16 replaces a lone
# low surrogate and a high surrogate at buffer end without throwing, and the
# utf-8 BOM passes through as data instead of being stripped.
import codec

failures = ""

# Arm 1: gb18030 trail gap 0x7F -> FFFD + DEL passthrough.
d = codec.decode(b"\x81\x7f", "gb18030")
if d != chr(0xFFFD) + chr(0x7F) {
    failures += "trail 0x7f broke; "
}

# Arm 2: gb18030 trail gaps 0x3A-0x3F -> FFFD + ASCII reprocess.
if codec.decode(b"\x81\x3a", "gb18030") != chr(0xFFFD) + ":" {
    failures += "trail 0x3a broke; "
}
if codec.decode(b"\x81\x2f", "gb18030") != chr(0xFFFD) + "/" {
    failures += "trail 0x2f broke; "
}
if codec.decode(b"\x81\x3f", "gb18030") != chr(0xFFFD) + "?" {
    failures += "trail 0x3f broke; "
}

# Arm 3: truncated quad shapes at end of buffer.
if codec.decode(b"\x81\x30\x81", "gb18030") != chr(0xFFFD) + "0" + chr(0xFFFD) {
    failures += "quad truncated at end broke; "
}
if codec.decode(b"\x95\x32", "gb18030") != chr(0xFFFD) + "2" {
    failures += "quad lead+digit truncation broke; "
}

# Arm 4: invalid fourth byte splits into per-position replacements.
if codec.decode(b"\x81\x30\x81\x3a", "gb18030") != chr(0xFFFD) + "0" + chr(0xFFFD) + ":" {
    failures += "quad invalid 4th byte broke; "
}

# Arm 5: name dispatch is exact-match and case-sensitive.
for badName : ["UTF-8", "gbk", "utf-32"] {
    raised = false
    try {
        codec.decode(b"\x41", badName)
    } catch e : ValueError {
        raised = true
    }
    if !raised {
        failures += "unknown encoding name '" + badName + "' must raise ValueError; "
    }
}

# Arm 6: utf-16 tail edges - lone low surrogate, high surrogate at end.
if codec.decode(b"\x00\xd8", "utf-16le") != chr(0xFFFD) {
    failures += "high surrogate at buffer end broke; "
}
if codec.decode(b"\x00\xdc\x41\x00", "utf-16le") != chr(0xFFFD) + "A" {
    failures += "lone low surrogate broke; "
}

# Arm 7: utf-8 BOM is data, not stripped.
if codec.decode(b"\xef\xbb\xbf\x41", "utf-8") != chr(0xFEFF) + "A" {
    failures += "utf-8 BOM handling broke; "
}

assert(failures == "", failures)
<: "test_codec_gb18030_trail_edges: PASS"
