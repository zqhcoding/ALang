#!al
# input() parsed a leading-zero line as octal via base-0 strtoll ("0644"
# -> 420, contradicting int("0644") -> 644) and returned void for an empty
# line, indistinguishable from EOF. Base-10 parsing and "" for an empty
# line now match the SPEC int() semantics and keep the EOF sentinel unique.
feedInput("0644\n")
v = input()
assert(type(v).name == "int")
assert(v == 644)

feedInput("\n")
e = input()
assert(type(e).name == "str")
assert(e == "")

feedInput("3.14\n")
f = input()
assert(type(f).name == "float")
assert(f == 3.14)

feedInput("plain text\n")
s = input()
assert(type(s).name == "str")
assert(s == "plain text")
<: "input matrix ok"
