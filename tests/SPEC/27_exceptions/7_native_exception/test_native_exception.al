#!al
# SPEC §27.7: Exception native class
e = Exception("custom")
assert(type(e).name == "Exception")
assert(e.message == "custom")

e2 = Exception()
assert(type(e2).name == "Exception")

try { throw Exception("err") } catch ex { assert(ex.message == "err") }

<: "PASS: §18.1.4 Exception native class\n"
