#!al

# SPEC 10.6.11: Prefix/suffix strip

# strip(prefix) removes matching prefix
s = "hello.py"
assert(s.strip("hello.") == "py")
s2 = "hello"
assert(s2.strip("he") == "llo")
assert(s2.strip("x") == "hello")
e = ""
assert(e.strip("x") == "")

# rstrip(suffix) removes matching suffix
s3 = "hello.py"
assert(s3.rstrip(".py") == "hello")
s4 = "hello"
assert(s4.rstrip("lo") == "hel")
assert(s4.rstrip("x") == "hello")

<: "PASS: §10.6.11 strip\n"
