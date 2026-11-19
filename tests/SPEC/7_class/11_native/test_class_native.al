#!al
# native classes (Exception)
e = Exception("test")
assert(type(e).name == "Exception")
assert(e.message == "test")
<: "PASS: native class\n"
