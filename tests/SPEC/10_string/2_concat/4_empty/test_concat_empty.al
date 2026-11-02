#!al

# SPEC 10.2.4: Concatenation with empty string

empty = ""
non_empty = "text"

result1 = empty + non_empty
assert(result1 == "text")

result2 = non_empty + empty
assert(result2 == "text")

result3 = empty + empty
assert(result3 == "")

result4 = "" + "hello"
assert(result4 == "hello")

result5 = "hello" + ""
assert(result5 == "hello")

<: "PASS: §10.2.4 empty concat\n"
