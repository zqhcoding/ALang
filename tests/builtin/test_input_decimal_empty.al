#!al
# input() returns the line as a str (mainstream contract: no type
# inference -- Python 3 / JS / Java / C# / Go / Rust all return str).
# Parsing is explicit: int()/float() on the returned string. "" for an
# empty line keeps the EOF sentinel unique. feedInput drives stdin.
feedInput("0644\n")
v = input()
assert(type(v).name == "str", "input returns str, got " + type(v).name)
assert(v == "0644", "the raw line text is preserved, got " + v)
assert(int(v) == 644, "explicit int() parses base 10")

feedInput("\n")
e = input()
assert(type(e).name == "str")
assert(e == "")

feedInput("3.14\n")
f = input()
assert(type(f).name == "str", "numeric text stays str, got " + type(f).name)
assert(float(f) == 3.14, "explicit float() parses it")

feedInput("plain text\n")
s = input()
assert(s == "plain text", "unquoted text returns as-is, got " + s)
<: "input matrix ok"
