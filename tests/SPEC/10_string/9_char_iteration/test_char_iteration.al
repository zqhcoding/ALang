#!al

# SPEC 10.9: Character (codepoint) iteration

s = "你好"
count = 0
chars = []
for ch : s {
    chars.append(ch)
    count = count + 1
}
assert(count == 2)
assert(chars[0] == "你")
assert(chars[1] == "好")

# Equivalent: for i : range(s.len)
it = "你好"
expected = ["你", "好"]
for i : range(it.len) {
    assert(it[i] == expected[i])
}

# split("") returns character list
s3 = "你好"
chars2 = s3.split("")
assert(chars2.len == 2)
assert(chars2[0] == "你")
assert(chars2[1] == "好")

<: "PASS: §10.9 char iteration\n"
