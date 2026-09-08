#!al
# SPEC §16.1.5: `''` single quotes fully equivalent to double quotes

s = 'hello'
assert(s == "hello")
assert(s.len == 5)

e = ''
assert(e.len == 0)

# escapes work the same way
esc = 'it\'s'
assert(esc == "it's")

# the other quote needs no escaping inside
mixed = 'a"b'
assert(mixed == "a\"b")

dq = "it's fine"
sq = 'it\'s fine'
assert(dq == sq)

<: "PASS: §16.1.5 single quotes"
