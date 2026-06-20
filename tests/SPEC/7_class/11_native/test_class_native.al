#!al
# §7.11: native classes (Exception)
e = Exception("test")
assert(type(e).name == "exception")
assert(e.message == "test")
<: "PASS: §7.11 native class\n"
