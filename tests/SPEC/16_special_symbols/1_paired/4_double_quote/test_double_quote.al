#!al
# SPEC §16.1.4: `""` double-quoted string literals, escapes, multi-line

s = "hello world"
assert(s.len == 11)
assert(s == "hello" + " " + "world")

# empty string
empty = ""
assert(empty.len == 0)

# escape sequences
q = "she said \"hi\""
assert(q.find("\"") >= 0)
assert(q == "she said \"hi\"")
assert(q.len == 13)

tab = "a\tb"
assert(tab.len == 3)
nl = "a\nb"
assert(nl.len == 3)

# string may span lines directly (newline kept)
multi = "line1
line2"
assert(multi.len == 11)
assert(multi.find("\n") == 5)

<: "PASS: §16.1.4 double quotes"
