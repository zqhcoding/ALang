#!al
# Stage 3 lexer: string literal edges (SPEC §2.3, §9.1, §9.5)
# - both quote kinds are equivalent and may embed the opposite quote
# - strings may contain raw newlines (multi-line strings, SPEC §9.5)
# - string content is byte-transparent: valid UTF-8 (2-4 bytes) passes
#   through and .len counts codepoints
# - the SPEC §22 table claims a 4096-char lexer line cap, but the lexer
#   scans much longer lines fine — see test_long_string_line.al and the
#   reviews/stage3_report.md (SPEC mismatch finding)

s1 = "hello"
s2 = 'world'
assert(s1 + " " + s2 == "hello world")

# opposite quote embedded raw / escaped
q1 = '"'
q2 = "'"
q3 = "\""
q4 = '\''
assert(q1.len == 1 && q2.len == 1)
assert(q1 == q3)
assert(q2 == q4)

# raw multi-line string: one string token spanning two lines
multi = "line1
line2"
assert(multi.len == 11)
assert(multi == "line1\nline2")

# triple-quote comment inside a line must not eat the string
t = "a" '''c''' + "b"
assert(t == "ab")

# UTF-8 passthrough: é (2 bytes) and 中 (3 bytes) are single codepoints
e = "é"
zh = "中"
assert(e.len == 1)
assert(zh.len == 1)
mixed = "héllo中"
assert(mixed.len == 6)

# bytes literal: \xNN is the RAW byte (no UTF-8 encoding), unlike strings
b = b"\xff"
assert(b.len == 1)
a = b"\x41"
assert(a.len == 1)

<: "string edges PASS"
