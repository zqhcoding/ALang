#!al
# SPEC 21.3.4: `""` double-quoted string literals, escapes, multi-line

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

# escape sequences: \u / \U / octal / \e (SPEC 10.3.7 / 9.3.8)
u = "\u4f60"
assert(u == "你")
U = "\U0001F600"
assert(U == chr(0x1F600))
oct = "\101\012"
assert(oct == "A\n")
esc = "\e[0m"
assert(esc.len == 4)
assert(esc[0] == chr(27))

# string may span lines directly (newline kept)
multi = "line1
line2"
assert(multi.len == 11)
assert(multi.find("\n") == 5)

<: "PASS: 16.1.4 double quotes"
