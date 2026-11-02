#!al

# SPEC 10.6.6: Replace substrings

s = "hello world"
result = s.replace("world", "earth")
assert(result == "hello earth")

# Replace multiple occurrences
s2 = "aaa"
result = s2.replace("a", "b")
assert(result == "bbb")

# Replace single char
s3 = "hello"
result = s3.replace("l", "x")
assert(result == "hexxo")

# Replace with empty (removal)
result = s3.replace("l", "")
assert(result == "heo")

# No match
result = s3.replace("xyz", "abc")
assert(result == "hello")

<: "PASS: §10.6.6 replace\n"
