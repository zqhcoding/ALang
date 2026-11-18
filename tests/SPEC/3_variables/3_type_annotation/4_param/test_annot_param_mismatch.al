#!al
# SPEC 3.3.4: parameter annotations are real constraints -- a mismatched
# argument throws a catchable TypeError reported at the call site.
function Foo(a : int) {
    return a
}

assert(Foo(5) == 5)

try {
    Foo("s")
    assert(false, "annotation mismatch must throw")
} catch e : TypeError {
    assert(e.message.find("parameter 'a' expects 'int', got 'str'") >= 0)
}
<: "PASS: §3.3.4 parameter annotation mismatch throws TypeError\n"
