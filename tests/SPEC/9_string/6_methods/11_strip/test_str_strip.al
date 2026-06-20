#!al

# §9.6.11: Prefix/suffix strip

# strip(prefix) removes matching prefix
s = "hello.py"
assert(s.strip("hello.") == "py")
s2 = "hello"
assert(s2.strip("he") == "llo")
assert(s2.strip("x") == "hello")
e = ""
assert(e.strip("x") == "")

# rStrip(suffix) removes matching suffix
s3 = "hello.py"
assert(s3.rStrip(".py") == "hello")
s4 = "hello"
assert(s4.rStrip("lo") == "hel")
assert(s4.rStrip("x") == "hello")

<: "PASS: §9.6.11 strip\n"
